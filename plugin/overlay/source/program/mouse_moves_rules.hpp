#pragma once

#include "clip_text.hpp"

#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <initializer_list>

/*
 * Toetsenbord en muis : bogen kiezen, whistle sprinten en de namen van de toetsen, zonder spelcode (tools/test_mouse_rules.cpp).
 * De launcher zet er twee bits voor in regel M (mouse_rules.hpp, BowKey en WhistleKey) en stuurt de namen in een eigen regel.
 */
namespace coop::mouse {

    /* Hoeveel bogen verder. Een tik van het wiel is er een ; met de toets vast telt de muis opzij net als bij de andere balken. */
    class BowPick {
    public:
        static constexpr int MousePerPlace = 90;

        constexpr int Step(bool held, int wheel, int dx) {
            if (!held) {
                m_Mouse = 0;
                return 0;
            }
            m_Mouse += dx;
            const int places = m_Mouse / MousePerPlace;
            m_Mouse -= places * MousePerPlace;
            return wheel + places;
        }

    private:
        int m_Mouse = 0;
    };

    /* De plek na zoveel tikken, rond. now : -1 als Link geen boog draagt. */
    constexpr int NextBow(int now, int count, int ticks) {
        if (count <= 0 || ticks == 0)
            return now;
        const int from = now >= 0 ? now : ticks > 0 ? -1 : 0;
        return ((from + ticks) % count + count) % count;
    }

    /*
     * Whistle sprinten : fluiten blijven vasthouden en B tikken. Geteld in beelden, want het spel ziet een druk alleen als hij minstens een
     * beeld los was ; op tijd zou een tik bij 15 beelden per seconde wegvallen. off 0 : B blijft vast ; on 0 : geen B (allebei om te meten).
     */
    struct Rhythm {
        int m_On = 1, m_Off = 1;     /* beelden B in, beelden B los */
        bool m_Whistle = true;
        constexpr bool operator==(const Rhythm&) const = default;
    };

    /* Kan het hier ? Brief : even van de grond (een randje), dan blijft het fluiten nog even staan maar zonder B. */
    enum class Footing { No, Brief, Yes };

    class WhistleRun {
    public:
        static constexpr int LeadFrames = 2;     /* eerst fluiten, dan pas B */
        static constexpr int BriefFrames = 6;

        struct Out { bool m_Active = false, m_Whistle = false, m_B = false; };

        /* Een keer per beeld. */
        constexpr Out Step(bool held, Footing footing, const Rhythm& r) {
            m_Brief = footing == Footing::Brief ? m_Brief + 1 : 0;
            if (!held || footing == Footing::No || m_Brief > BriefFrames || (footing == Footing::Brief && m_Frame == 0)) {
                m_Frame = 0;
                return {};
            }
            if (footing == Footing::Brief)
                return { true, r.m_Whistle, false };
            const int at = m_Frame++ - LeadFrames, round = r.m_On + r.m_Off;
            return { true, r.m_Whistle, at >= 0 && round > 0 && at % round < r.m_On };
        }

    private:
        int m_Frame = 0, m_Brief = 0;
    };

    /* Regel "K <ja> <nee>" : de toetsen die bij linkerstick en rechterstick indrukken horen. "-" : geen ; "_" is een spatie. */
    struct Keys {
        static constexpr int Max = 12;
        char m_Yes[Max + 1] = {}, m_No[Max + 1] = {};
        constexpr bool operator==(const Keys&) const = default;
    };

    constexpr bool ParseKeys(const char* p, const char* end, Keys& out) {
        if (end - p < 2 || p[0] != 'K' || p[1] != ' ')
            return false;
        p += 2;
        Keys k;
        for (char* to : { k.m_Yes, k.m_No }) {
            int n = 0;
            for (; p < end && *p != ' '; p++) {
                if (n >= Keys::Max || *p < 0x21 || *p > 0x7e)
                    return false;
                to[n++] = *p;
            }
            if (n == 0 || (to == k.m_Yes) != (p < end))
                return false;
            if (p < end)
                p++;
            if (n == 1 && to[0] == '-')
                to[0] = '\0';
            for (int i = 0; n > 1 && i < n; i++)
                if (to[i] == '_')
                    to[i] = ' ';
        }
        out = k;
        return true;
    }

    /* Regel "R <aan> <uit> <fluiten>", alleen in de testbouw : het ritme van B om te meten. */
    constexpr bool ParseRhythm(const char* p, const char* end, Rhythm& out) {
        if (end - p != 7 || p[0] != 'R' || p[1] != ' ' || p[3] != ' ' || p[5] != ' ' || p[2] < '0' || p[2] > '9' || p[4] < '0' || p[4] > '9'
            || (p[6] != '0' && p[6] != '1') || (p[2] == '0' && p[4] == '0'))
            return false;
        out = { p[2] - '0', p[4] - '0', p[6] == '1' };
        return true;
    }

    /* Wat er gevraagd wordt, met de namen van de toetsen erin. */
    enum class Ask {
        YesNo,       /* ja / nee */
        Again,       /* nog eens / terug */
        Join,        /* mee? alleen ja */
        OnlyYes,     /* onder de minimap */
        OldWorld,    /* ja / nieuw, achter een vraag in het pauzemenu */
        Tail,        /* ja / nee, achter een vraag in het pauzemenu */
    };

    constexpr int Letters(const char* s) {
        int n = 0;
        for (; *s != '\0'; s++)
            n += (static_cast<unsigned char>(*s) & 0xc0) != 0x80;
        return n;
    }

    /* Kan deze vraag met toetsen ? Zonder toets hoort de tekst van de controller er te staan. */
    constexpr bool HasKeys(Ask ask, const Keys& keys) {
        return keys.m_Yes[0] != '\0' && (ask == Ask::Join || ask == Ask::OnlyYes || keys.m_No[0] != '\0');
    }

    /* De duidelijke zin, of de korte. */
    inline void KeyLine(char (&out)[96], Ask ask, bool brief, const Keys& keys, bool english) {
        struct Pair { const char* m_Nl; const char* m_En; };
        static constexpr Pair Lines[][2] = {
            { { "Houd %s ingedrukt = ja, %s = nee", "Hold %s = yes, %s = no" }, { "Houd %s = ja, %s = nee", "Hold %s = yes, %s = no" } },
            { { "Houd %s = nog eens, %s = terug", "Hold %s = again, %s = back" }, { "%s = nog eens, %s = terug", "%s = again, %s = back" } },
            { { "Mee? Houd %s ingedrukt", "Join? Hold %s" }, { "Mee? Houd %s", "Join? Hold %s" } },
            { { "Houd %s = ja", "Hold %s = yes" }, { "%s = ja", "%s = yes" } },
            { { "Houd %s: ja \xc2\xb7 %s: nieuw", "Hold %s: yes \xc2\xb7 %s: new" }, { "%s: ja \xc2\xb7 %s: nieuw", "%s: yes \xc2\xb7 %s: new" } },
            { { "Houd %s: ja \xc2\xb7 %s: nee", "Hold %s: yes \xc2\xb7 %s: no" }, { "%s: ja \xc2\xb7 %s: nee", "%s: yes \xc2\xb7 %s: no" } },
        };
        const Pair& p = Lines[static_cast<int>(ask)][brief ? 1 : 0];
        std::snprintf(out, sizeof(out), english ? p.m_En : p.m_Nl, keys.m_Yes, keys.m_No);
    }

    /* Hooguit max tekens : past de duidelijke zin niet (een muisknop heeft een lange naam), dan de korte. false : geen toets bekend. */
    inline bool KeyText(char* out, std::size_t cap, int max, Ask ask, const Keys& keys, bool english) {
        if (!HasKeys(ask, keys))
            return false;
        char line[96];
        KeyLine(line, ask, false, keys, english);
        if (Letters(line) > max)
            KeyLine(line, ask, true, keys, english);
        coop::ClipText(out, cap, line, max);
        return true;
    }

    /* "<vraag> · Houd C: ja · V: nee" in het pauzemenu. Te lang : dan wordt de vraag ingekort, nooit de toetsen. */
    inline bool KeyQuestion(char* out, std::size_t cap, int max, const char* question, Ask ask, const Keys& keys, bool english) {
        if (!HasKeys(ask, keys))
            return false;
        char line[96], head[128];
        KeyLine(line, ask, false, keys, english);
        if (Letters(question) + 3 + Letters(line) > max)
            KeyLine(line, ask, true, keys, english);
        coop::ClipText(head, sizeof(head), question, max - 3 - Letters(line));
        std::snprintf(out, cap, "%s \xc2\xb7 %s", head, line);
        return true;
    }

}
