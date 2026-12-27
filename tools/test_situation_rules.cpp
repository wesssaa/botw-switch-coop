/* Regels van situation_rules.hpp : eigen toetsen op de motor, het paard en met Magnesis, en er blijft niets hangen. */
#include "situation_rules.hpp"
#include "mouse_rules.hpp"

#include <cstdio>
#include <cstring>
#include <initializer_list>

using namespace coop::situation;

static int s_Bad = 0;
static void Check(bool ok, const char* what) {
    if (!ok) s_Bad++;
    std::printf("%s %s\n", ok ? "goed" : "FOUT", what);
}

constexpr std::uint64_t A = 1, B = 2, X = 4, Y = 8, L = 1u << 16, U = 1u << 17, R = 1u << 18, D = 1u << 19;

/* Zoals de mod het samenvoegt (mouse_input.cpp, Read en input_inject.cpp) : ryujinx is het gewone toetsenbord, own wat de launcher stuurt. */
static Pad Give(Layout& layout, Kind kind, const Pad& ryujinx, std::uint64_t buttons, std::uint32_t sticks) {
    const bool own = kind != Kind::Normal;
    layout.Step(kind, own ? buttons : ryujinx.m_Buttons);
    Pad pad = own ? Instead(ryujinx, sticks) : ryujinx;
    pad.m_Buttons = (pad.m_Buttons | (own ? buttons : 0)) & ~layout.Dead();
    return pad;
}

int main() {
    const Pad w { U, 0, Full, 0, 0 }, e { A, 0, 0, 0, 0 }, wd { U | R, Slant, Slant, 0, 0 };
    {
        Layout k;
        Check(Give(k, Kind::Normal, w, 0, 0) == w && Give(k, Kind::Normal, wd, 0, 0) == wd && Give(k, Kind::Normal, e, 0, 0) == e, "gewoon : precies wat Ryujinx geeft");
        Check(Give(k, Kind::Motor, w, A, 0) == Pad { A, 0, 0, 0, 0 }, "motor : W is gas, meteen, en de stick blijft stil");
        Check(Give(k, Kind::Motor, wd, A, 4) == Pad { A | R, Full, 0, 0, 0 }, "motor : gas en sturen is helemaal opzij, niet schuin");
        Check(Give(k, Kind::Motor, w, A, 8) == Pad { A | D, 0, -Full, 0, 0 }, "motor : gas en wheelie, de stick naar achteren");
        Check(Give(k, Kind::Motor, w, A, 8 | 1) == Pad { A | D | L, -Slant, -Slant, 0, 0 }, "motor : schuin zoals Ryujinx het doet");
        Check(Give(k, Kind::Motor, w, A, 5) == Pad { A, 0, 0, 0, 0 } && Give(k, Kind::Motor, w, A, 10) == Pad { A, 0, 0, 0, 0 }, "twee kanten tegelijk : geen");
        Check(Give(k, Kind::Motor, {}, 0, 0x40).m_RX == Full && Give(k, Kind::Motor, {}, 0, 0x20) == Pad { 1u << 21, 0, 0, 0, Full }, "rechterstick met toetsen blijft werken");
        const Pad stick { A | U, 9000, 21000, 0, 0 };
        Check(Instead(stick, 1) == stick, "een echte stick en zijn knoppen blijven zoals ze zijn");
        Check(FromKeys(0, 0) && FromKeys(-32767, 0) && FromKeys(23170, -23169) && !FromKeys(32767, 12000) && !FromKeys(15000, 0), "herkent de stand van toetsen");
    }
    {
        Layout k;
        Give(k, Kind::Motor, {}, 0, 0);
        Give(k, Kind::Motor, { B, 0, 0, 0, 0 }, 0, 8);   /* Shift is de wheelie */
        Check(Give(k, Kind::Normal, { B, 0, 0, 0, 0 }, 0, 0).m_Buttons == 0, "menu open met de wheelie nog vast : geen terug");
        Check(Give(k, Kind::Normal, { B, 0, 0, 0, 0 }, 0, 0).m_Buttons == 0, "ook niet als hij vast blijft");
        Give(k, Kind::Normal, {}, 0, 0);
        Check(Give(k, Kind::Normal, { B, 0, 0, 0, 0 }, 0, 0).m_Buttons == B, "losgelaten en opnieuw : gewoon terug");
        Give(k, Kind::Normal, {}, 0, 0);
        Check(Give(k, Kind::Motor, w, A, 0).m_Buttons == A, "met W vast uit het menu : meteen weer gas");
        Give(k, Kind::Normal, {}, 0, 0);
        Give(k, Kind::Normal, { B, 0, 0, 0, 0 }, 0, 0);
        Check(Give(k, Kind::Horse, { B, 0, 0, 0, 0 }, A, 0).m_Buttons == 0, "op het paard met Shift nog vast : geen sprint uit zichzelf");
        Give(k, Kind::Horse, {}, 0, 0);
        Give(k, Kind::Horse, { B, 0, 0, 0, 0 }, A, 0);
        Check(Give(k, Kind::Normal, { B, 0, 0, 0, 0 }, 0, 0).m_Buttons == 0, "van het paard met Shift vast : geen B");
        Layout same;
        Give(same, Kind::Normal, { Y, 0, 0, 0, 0 }, 0, 0);
        Check(Give(same, Kind::Horse, { Y, 0, 0, 0, 0 }, Y, 0).m_Buttons == Y, "een knop die hetzelfde blijft, loopt gewoon door");
    }
    {
        /* Elke volgorde : alles los is altijd alles los, en daarna is alles weer gewoon. */
        unsigned seed = 7;
        const auto next = [&] { return seed = seed * 1103515245u + 12345u, seed >> 16; };
        bool clean = true;
        for (int round = 0; round < 3000; round++) {
            Layout k;
            auto kind = Kind::Normal;
            for (int i = 0; i < 40; i++) {
                if (next() % 4 == 0)
                    kind = static_cast<Kind>(next() % Kinds);
                Give(k, kind, { next() & 0xffffu, 0, 0, 0, 0 }, next() & 0xffffu, next() & 0xffu);
            }
            clean = clean && Give(k, kind, {}, 0, 0) == Pad {} && Give(k, Kind::Normal, {}, 0, 0) == Pad {} && Give(k, Kind::Normal, { A | B | X | Y, 0, 0, 0, 0 }, 0, 0).m_Buttons == (A | B | X | Y);
        }
        Check(clean, "3000 willekeurige ritten : er blijft nooit iets hangen");
    }
    {
        Tell t;
        Check(t.Step(false, Kind::Motor) == -1, "een oudere launcher krijgt nooit iets terug");
        Check(t.Step(true, Kind::Normal) == 0 && t.Step(true, Kind::Normal) == -1 && t.Step(true, Kind::Horse) == 2 && t.Step(true, Kind::Horse) == -1, "elke verandering een keer");
        t.Fresh();
        Check(t.Step(true, Kind::Horse) == 2, "opnieuw verbonden : opnieuw melden");
    }
    {
        Reach r;
        Check(r.Step(1000, 0) == 0 && r.Step(1000, -1) == Reach::Up && r.Step(1100, 0) == Reach::Up && r.Step(1140, 0) == 0, "Magnesis : wiel omhoog is even verder weg");
        Check(r.Step(2000, 3) == Reach::Down && r.Step(2380, 0) == Reach::Down && r.Step(2400, 0) == 0, "Magnesis : drie tikken omlaag is drie keer zo lang dichterbij");
        r.Step(3000, -4);
        Check(r.Step(3050, 1) == Reach::Down && r.Step(3200, 0) == 0, "Magnesis : terugdraaien werkt meteen");
        r.Step(4000, 500);
        Check(r.Step(4000 + Reach::TickMs * Reach::Most, 0) == 0, "Magnesis : hard draaien loopt niet lang door");
        r.Step(9000, 1); r.Reset();
        Check(r.Step(9001, 0) == 0, "Magnesis : losgelaten, dan stopt het");
    }
    {
        using namespace coop::mouse;
        const auto parse = [](const char* t, Sample& s) { return ParseLine(t, t + std::strlen(t), s); };
        Sample s;
        Check(parse("M 1 2 3 800009 1 100 65 20 180 0", s) && s.m_Situations && s.m_Situation == 0 && s.m_Buttons == 9 && s.m_Sticks == 0, "regel : de launcher kent de situaties");
        Check(parse("M 1 2 3 800001 1 100 65 20 180 0 1 c4", s) && s.m_Situation == 1 && s.m_Sticks == 0xc4 && s.m_Buttons == 1, "regel : met de situatie en de sticks");
        Check(parse("M 1 2 3 9 1 100 65 20 180 0", s) && !s.m_Situations && s.m_Situation == 0 && s.m_Sticks == 0, "regel : een oudere launcher blijft werken");
        bool bad = false;
        for (const char* t : { "M 1 2 3 9 1 100 65 20 180 0 1", "M 1 2 3 9 1 100 65 20 180 0 ", "M 1 2 3 9 1 100 65 20 180 0 1 ", "M 1 2 3 9 1 100 65 20 180 0 1 1ff", "M 1 2 3 9 1 100 65 20 180 0 1 3 4",
                 "M 1 2 3 9 1 100 65 20 180 0 99 3", "M 1 2 3 9 1 100 65 20 180", "M 1 2 3 9 1 100 65 20 180 " })
            bad = bad || parse(t, s);
        Check(!bad, "regel : half of onzin telt niet");
    }
    std::printf("%s : %d fout\n", s_Bad == 0 ? "ALLES GOED" : "NIET GOED", s_Bad);
    return s_Bad != 0;
}
