#pragma once

#include "minigame_rules.hpp"

#include <cstdint>
#include <cstdio>
#include <cstring>

/*
 * Teksten van het bord en van de spelleider bij de minigames (minigame_signs.cpp). Los van het spel, zodat
 * tools/test_minigame_signs.cpp ze kan nalopen : hooguit 3 regels per bladzijde en 40 tekens per regel, zoals het spel zelf.
 * '\n' is een nieuwe regel, '\f' een nieuwe bladzijde, {X} de knop of toets van deze speler (icon_words.hpp, met FillPages).
 */
namespace coop::minigame_signs {

    enum class Kind : std::uint8_t { Surf, Glide, Climb, Bow };

    constexpr int LineChars = 40, PageLines = 3;
    constexpr int TextBytes = 640;

    /* Aan het begin van de vaste naam van het spel ("surf1") ; anders aan de manier van de baan. */
    inline Kind KindOf(const char* id, minigame_rules::Way way) {
        const auto starts = [&](const char* word) { return std::strncmp(id, word, std::strlen(word)) == 0; };
        if (starts("surf"))
            return Kind::Surf;
        if (starts("bow") || starts("boog") || starts("arch"))
            return Kind::Bow;
        if (starts("glide") || starts("zweef"))
            return Kind::Glide;
        if (starts("climb") || starts("klim"))
            return Kind::Climb;
        return way == minigame_rules::Way::Fly ? Kind::Glide : way == minigame_rules::Way::Climb ? Kind::Climb : Kind::Surf;
    }

    /* Laatste bladzijde van elk bord : wat op slot is (minigame_lock). */
#define COOP_LOCKED_EN "\fRunes, food, champion powers and\ntravel do not work here. To quit,\nuse the minigames menu."
#define COOP_LOCKED_NL "\fRunen, eten, krachten en reizen werken\nhier niet. Stoppen kan in het menu\nbij de minigames."

    inline const char* SignText(Kind kind, bool english) {
        switch (kind) {
            case Kind::Surf:
                return english
                    ? "Shield surfing\nPass every gate and be first\nat the bottom.\f"
                      "How to surf: hold {ZL}, jump with {X},\nthen press {A} in the air.\f"
                      "Steer with {LS}.\n{X} is a jump, {B} is getting off.\f"
                      "Missed a gate or fell? You go back to\nthe last gate. The clock keeps running." COOP_LOCKED_EN
                    : "Schildsurfen\nGa door alle poorten en wees\nals eerste beneden.\f"
                      "Zo surf je: houd {ZL} vast, spring met {X}\nen druk in de lucht op {A}.\f"
                      "Sturen doe je met {LS}.\n{X} is springen, {B} is afstappen.\f"
                      "Poort gemist of gevallen? Dan ga je\nterug naar de laatste poort.\nDe klok loopt door." COOP_LOCKED_NL;
            case Kind::Glide:
                return english
                    ? "Gliding race\nFly through all the gates.\nThe fastest player wins.\f"
                      "Jump with {X}. Press {X} again in the air\nto open your paraglider.\f"
                      "Steer with {LS}. {B} closes the\nparaglider, so you drop faster.\f"
                      "Everyone has three full stamina wheels.\nEvery gate fills them up again.\f"
                      "Only land on the platforms. Missed a\ngate or fell? You go back to the last\ngate." COOP_LOCKED_EN
                    : "Zweefrace\nVlieg door alle poorten.\nDe snelste wint.\f"
                      "Spring met {X}. Druk in de lucht nog een\nkeer op {X}: je zweefdoek gaat open.\f"
                      "Sturen doe je met {LS}.\nMet {B} gaat het doek dicht en val je\nsneller.\f"
                      "Iedereen heeft drie volle wielen\nuithoudingsvermogen. Elke poort maakt\nze weer vol.\f"
                      "Land alleen op de platforms.\nPoort gemist of gevallen? Dan ga je\nterug naar de laatste poort." COOP_LOCKED_NL;
            case Kind::Climb:
                return english
                    ? "Climbing race\nThe first one at the top wins.\f"
                      "Walk into the wall to climb.\nPick your way with {LS}.\f"
                      "{X} is a leap: faster, but it costs a\nlot of stamina. {B} is letting go.\f"
                      "Rest on the ledges. Each one counts as\na gate and fills up your stamina." COOP_LOCKED_EN
                    : "Klimrace\nWie het eerst boven is, wint.\f"
                      "Loop tegen de wand om te klimmen.\nKies je weg met {LS}.\f"
                      "{X} is een sprong: sneller, maar het kost\nveel kracht. Met {B} laat je los.\f"
                      "Rust uit op de richels. Elke richel is\neen poort en maakt je\nuithoudingsvermogen weer vol." COOP_LOCKED_NL;
            case Kind::Bow:
                return english
                    ? "Archery\nGet as many points as you can\nin two minutes.\f"
                      "Hold {ZR} to draw your bow.\nAim with {RS} and let go\nto shoot.\f"
                      "Arrows drop over a distance,\nso aim a little higher when it is far.\f"
                      "Far and moving targets give more.\nWho hits a target first, gets it." COOP_LOCKED_EN
                    : "Boogschieten\nHaal in twee minuten zoveel mogelijk\npunten.\f"
                      "Houd {ZR} vast om je boog te spannen.\nRicht met {RS} en laat los\nom te schieten.\f"
                      "Een pijl zakt onderweg. Richt bij een\ndoel ver weg dus iets hoger.\f"
                      "Ver weg of in beweging: meer punten.\nWie een doel het eerst raakt,\nkrijgt het." COOP_LOCKED_NL;
        }
        return "";
    }

#undef COOP_LOCKED_EN
#undef COOP_LOCKED_NL

    /* Wat de spelleider weet. Tijden 0 : nog geen ; m_Finished en m_OutOfTime gaan over de laatste ronde. */
    struct Report {
        bool m_Finished = false, m_OutOfTime = false, m_Record = false;
        std::uint32_t m_TimeMs = 0, m_BestMs = 0;
        int m_Place = 0, m_Players = 1;
        int m_Points = 0, m_BestPoints = 0;            /* boogschieten : in plaats van de tijden */
    };

    /* Boogschieten : punten in plaats van een tijd. */
    inline void ScoreText(const Report& r, bool english, char* out, std::size_t cap) {
        char points[24];
        std::snprintf(points, sizeof(points), r.m_Points == 1 ? (english ? "%d point" : "%d punt") : english ? "%d points" : "%d punten", r.m_Points);
        int n = std::snprintf(out, cap, english ? "Time is up! You have\n%s." : "De tijd is om! Je hebt\n%s.", points);
        if (n > 0 && static_cast<std::size_t>(n) < cap && r.m_Players > 1 && r.m_Place > 0) {
            if (r.m_Place == 1)
                n += std::snprintf(out + n, cap - n, "%s", english ? "\fAnd nobody has more than you!" : "\fEn niemand heeft er meer dan jij!");
            else
                n += std::snprintf(out + n, cap - n, english ? "\fThat is place %d of %d." : "\fDat is plek %d van %d.", r.m_Place, r.m_Players);
        }
        if (n <= 0 || static_cast<std::size_t>(n) >= cap)
            return;
        if (r.m_Record)
            std::snprintf(out + n, cap - n, "%s", english ? "\fThat is your best score so far.\nWell done!" : "\fZoveel had je er nog nooit.\nKnap gedaan!");
        else if (r.m_BestPoints > 0)
            std::snprintf(out + n, cap - n, english ? "\fYour best score is still %d.\nTry again?" : "\fJe beste score blijft %d.\nNog een keer proberen?", r.m_BestPoints);
    }

    /* Voor de start (after onwaar) of na afloop. */
    inline void HostText(Kind kind, const Report& r, bool after, bool english, char* out, std::size_t cap) {
        char time[16], best[16];
        minigame_rules::TimeText(r.m_TimeMs, time, sizeof(time));
        minigame_rules::TimeText(r.m_BestMs, best, sizeof(best));
        if (after && r.m_Finished && kind == Kind::Bow) {
            ScoreText(r, english, out, cap);
            return;
        }
        if (after && r.m_OutOfTime) {
            std::snprintf(out, cap, "%s", english ? "The time is up! That happens to\neveryone.\fTake it a bit slower next time.\nThen you will get there."
                                                  : "De tijd is om! Dat overkomt iedereen.\fDoe het de volgende keer iets rustiger.\nDan kom je er wel.");
            return;
        }
        if (after && r.m_Finished) {
            int n = std::snprintf(out, cap, english ? "You made it! Your time is\n%s." : "Je bent er! Je tijd is\n%s.", time);
            if (n > 0 && static_cast<std::size_t>(n) < cap && r.m_Players > 1 && r.m_Place > 0) {
                if (r.m_Place == 1)
                    n += std::snprintf(out + n, cap - n, "%s", english ? "\fAnd nobody was faster than you!" : "\fEn niemand was sneller dan jij!");
                else
                    n += std::snprintf(out + n, cap - n, english ? "\fThat is place %d of %d for now." : "\fDat is voorlopig plek %d van %d.", r.m_Place, r.m_Players);
            }
            if (n > 0 && static_cast<std::size_t>(n) < cap) {
                if (r.m_Record)
                    std::snprintf(out + n, cap - n, "%s", english ? "\fThat is your best time so far.\nWell done!" : "\fDat is je beste tijd tot nu toe.\nKnap gedaan!");
                else
                    std::snprintf(out + n, cap - n, english ? "\fYour best time is still %s.\nTry again?" : "\fJe beste tijd blijft %s.\nNog een keer proberen?", best);
            }
            return;
        }
        const char* hello = "";
        switch (kind) {
            case Kind::Surf:
                hello = english ? "A smooth wooden track, a shield...\nWhat more do you need?\fHold {ZL}, jump with {X} and press {A}.\nStay between the flags and look\nfor the next gate."
                                : "Een gladde houten baan, een schild...\nWat wil je nog meer?\fHoud {ZL} vast, spring met {X} en druk\nop {A}. Blijf tussen de vlaggen en\nkijk uit naar de volgende poort.";
                break;
            case Kind::Glide:
                hello = english ? "Feel that wind? A fine day to fly.\fAlways look ahead to the next gate.\nThen you need to steer less."
                                : "Voel je die wind? Mooi weer om te\nvliegen.\fKijk steeds vooruit naar de volgende\npoort, dan hoef je minder te sturen.";
                break;
            case Kind::Climb:
                hello = english ? "That wall looks higher than it is.\nReally!\fDo not leap all the time. Who runs out\nof stamina halfway, falls."
                                : "Die wand lijkt hoger dan hij is.\nEcht waar!\fSpring niet de hele tijd. Wie\nhalverwege leeg is, valt.";
                break;
            case Kind::Bow:
                hello = english ? "A calm hand and a sharp eye,\nthat is all it takes.\fTake the easy targets first.\nA miss costs more time than you think."
                                : "Een rustige hand en een scherp oog,\nmeer heb je niet nodig.\fPak eerst de makkelijke doelen.\nMisschieten kost meer tijd dan je denkt.";
                break;
        }
        const int n = std::snprintf(out, cap, "%s", hello);
        if (r.m_BestPoints > 0 && n > 0 && static_cast<std::size_t>(n) < cap)
            std::snprintf(out + n, cap - n, english ? "\fYour best score here is %d.\nCan you beat it?" : "\fJe beste score hier is %d.\nKun je dat verbeteren?", r.m_BestPoints);
        else if (r.m_BestMs != 0 && n > 0 && static_cast<std::size_t>(n) < cap)
            std::snprintf(out + n, cap - n, english ? "\fYour best time here is %s.\nCan you beat it?" : "\fJe beste tijd hier is %s.\nKun je dat verbeteren?", best);
    }

    /* UTF-8 naar de tekst van het spel ; een nieuwe bladzijde is daar de code 0x0e, 0, 4, 0 (uit EventFlowMsg). Geeft het aantal tekens. */
    inline std::uint32_t ToGameText(const char* in, char16_t* out, std::uint32_t cap) {
        std::uint32_t n = 0;
        for (const auto* s = reinterpret_cast<const unsigned char*>(in); *s != 0 && n + 5 < cap; ) {
            std::uint32_t c = *s++;
            if (c == '\f') {
                out[n++] = 0x0e, out[n++] = 0, out[n++] = 4, out[n++] = 0;
                continue;
            }
            if (c >= 0xe0 && s[0] != 0 && s[1] != 0) {
                c = ((c & 0x0f) << 12) | ((s[0] & 0x3fu) << 6) | (s[1] & 0x3fu);
                s += 2;
            } else if (c >= 0xc0 && s[0] != 0)
                c = ((c & 0x1f) << 6) | (*s++ & 0x3fu);
            out[n++] = static_cast<char16_t>(c);
        }
        out[n] = 0;
        return n;
    }

}
