#pragma once

#include <cstdint>
#include <initializer_list>

/*
 * Regels voor de pijlen van de partner (arrows.cpp), zonder afhankelijkheden : na te rekenen tijdens het compileren
 * (tools/test_arrow_rules.cpp).
 */
namespace coop::arrow_rules {

    constexpr const char* Names[] = { "NormalArrow", "FireArrow", "IceArrow", "ElectricArrow", "BombArrow_A", "AncientArrow" };
    enum Kind : std::uint32_t { Normal, Fire, Ice, Electric, Bomb, Ancient, KindCount };
    static_assert(sizeof(Names) / sizeof(Names[0]) == KindCount);
    /* Ready : pijl uitgerust of op de boog, het nummer is het aantal dat er straks tegelijk vliegt. Gone : weg zonder inslag. */
    enum Phase : std::uint32_t { Ready, Flying, Impact, Gone, PhaseCount };
    constexpr std::uint32_t MaxVolley = 5;
    constexpr float MaxSpeed = 400.0f;

    constexpr bool Same(const char* a, const char* b) {
        while (*a != '\0' && *a == *b) {
            a++;
            b++;
        }
        return *a == *b;
    }

    constexpr int KindOf(const char* name) {
        for (std::uint32_t k = 0; k < KindCount; k++)
            if (Same(name, Names[k]))
                return static_cast<int>(k);
        return -1;
    }

    /* Hoeveel pijlen een boog tegelijk schiet (ActorInfo 1.9.0, bowIsLeadShot / bowLeadShotNum) ; spread : bonus "meer pijlen". */
    constexpr std::uint32_t VolleyOf(const char* bow, bool spread) {
        for (const char* three : { "Weapon_Bow_009", "Weapon_Bow_013", "Weapon_Bow_026", "Weapon_Bow_028", "Weapon_Bow_032", "Weapon_Bow_080" })
            if (Same(bow, three))
                return 3;
        if (Same(bow, "Weapon_Bow_040"))
            return 2;       /* snel achter elkaar */
        return !spread ? 1 : Same(bow, "Weapon_Bow_027") || Same(bow, "Weapon_Bow_030") ? 5 : 3;
    }

    /*
     * Een vuurpijl geeft een haard, en twee modules zien hem gaan : fire.cpp als het acteur weg is, arrows.cpp bij de inslag.
     * Verdwijnt hij in de vlucht (raak op een vijand), dan zien ze het allebei. fire.cpp onthoudt hier wat al gemeld is.
     */
    class GoneArrow {
    public:
        constexpr void Reported(std::uintptr_t actor, std::uint64_t frame) {
            m_Actor = actor;
            m_Frame = frame;
        }
        /* Nieuwe pijl op hetzelfde adres : die telt weer. */
        constexpr void Appeared(std::uintptr_t actor) {
            if (actor == m_Actor)
                m_Actor = 0;
        }
        constexpr bool Known(std::uintptr_t actor, std::uint64_t frame) const {
            return actor != 0 && actor == m_Actor && frame - m_Frame <= Frames;
        }

    private:
        static constexpr std::uint64_t Frames = 90; /* ~3 s : arrows.cpp wacht op een volledige lijst van het spel */
        std::uintptr_t m_Actor = 0;
        std::uint64_t m_Frame = 0;
    };

    constexpr float Dot(const float (&a)[3], const float (&b)[3]) { return a[0] * b[0] + a[1] * b[1] + a[2] * b[2]; }
    constexpr float Length(const float (&a)[3]) {
        const float sq = Dot(a, a);
        if (!(sq > 1.0e-10f))
            return 0.0f;
        float r = sq > 1.0f ? sq : 1.0f; /* wortel zonder <cmath>, bruikbaar in constexpr ; halveert eerst, dan snel precies */
        for (int i = 0; i < 40; i++) {
            const float next = 0.5f * (r + sq / r);
            if (next >= r)
                break;
            r = next;
        }
        return r;
    }

    /*
     * Komt deze bewegende pijl van onze boog ? Hij vliegt van Link weg, en zijn baan terug gaat vlak langs Link (chest : borst).
     * Zo tellen ook de zijpijlen van een waaier mee, en een pijl van een vijand of van opzij niet.
     */
    constexpr float BowReach = 1.8f;     /* dichterbij ligt hij nog op de boog */
    constexpr float BowMiss = 1.5f;      /* zo ver mag de baan terug langs Link gaan */
    constexpr bool FromBow(const float (&chest)[3], const float (&prev)[3], const float (&pos)[3]) {
        const float out[3] = { pos[0] - chest[0], pos[1] - chest[1], pos[2] - chest[2] };
        const float move[3] = { pos[0] - prev[0], pos[1] - prev[1], pos[2] - prev[2] };
        const float step = Length(move);
        if (step < 0.05f || Length(out) < BowReach)
            return false;
        const float along = Dot(out, move) / step;
        return along > 0.0f && Dot(out, out) - along * along < BowMiss * BowMiss;
    }

    /*
     * Ingeslagen : hij beweegt niet meer, of hij is opeens veel trager en gaat een andere kant op (hij zit vast in iets dat
     * beweegt). Alleen trager is niet genoeg : dat is ook het vertraagde beeld van richten in de sprong.
     */
    constexpr bool Stopped(const float (&move)[3], const float (&before)[3]) {
        const float now = Length(move), was = Length(before);
        if (now < 0.02f)
            return true;
        return was > 0.0f && now < 0.4f * was && Dot(move, before) < 0.7f * now * was;
    }

    /*
     * Ontploft een bompijl ? Uit main 1.9.0 : de pijl (main+0x92d998) gaat pas over op ontploffen als zijn chemische vorm in
     * toestand 4 staat. Daar komt hij alleen via vuur (toestand 2), en natte pijlen krijgen of houden geen vuur
     * (main+0x10f1184 en main+0x10f0f90) : dan blijft hij als gewone pijl steken. Zo ook in water.
     */
    enum BombLook : int { BombUnread = -1, BombLive, BombExploded, BombDud };
    struct BombShape {
        std::uint8_t m_State = 0, m_Asked = 0;  /* toestand nu en gevraagd : 0 gewoon, 2 brandt, 4 ontploft */
        float m_Rain = 0.0f, m_Wet = 0.0f;      /* regen nu, en hoe nat hij al is (0 tot 1) */
        float m_Water = 0.0f;                   /* hoe diep in water of ander nat */
        std::uint8_t m_WaterKind = 0;           /* 2 : iets dat vuur niet dooft */
    };
    constexpr BombLook LookBomb(const BombShape& s) {
        if (s.m_State == 4 || s.m_Asked == 4)
            return BombExploded;
        const bool lit = s.m_State == 2 || s.m_Asked == 2;
        return s.m_Wet > 0.75f || s.m_Rain > (lit ? 0.09f : 0.0f) || (s.m_Water > (lit ? 0.3f : 0.2f) && s.m_WaterKind != 2) ? BombDud : BombLive;
    }
    /* Na de ontploffing ruimt het spel hem in 16 beelden op. Zagen we die toestand niet, dan telt een droge pijl die zo kort
       na zijn laatste beweging weg is ook ; een pijl die blijft liggen is niet ontploft. */
    constexpr std::uint64_t BombGoneMs = 1500;
    constexpr bool BlastWhenGone(BombLook look, std::uint64_t stillMs) { return look != BombDud && stillMs < BombGoneMs; }

    /* Een inslag zonder ontploffing reist als Impact met snelheid 0 : een echte inslag heeft altijd zijn laatste snelheid, en
       de server en een oudere mod kijken daar bij een inslag niet naar (die laat hem dan ontploffen, zoals voorheen). */
    constexpr bool DudImpact(std::uint32_t kind, const float (&velocity)[3]) {
        return kind == Bomb && velocity[0] == 0.0f && velocity[1] == 0.0f && velocity[2] == 0.0f;
    }

    /*
     * De weg van de kopie. Onderweg komen er 20 plekken per seconde met een snelheid ; daartussen vliegt hij door en een
     * verschil met de vorige schatting verdwijnt in FixMs. Bij de inslag vliegt hij het laatste stuk nog af.
     */
    class Path {
    public:
        static constexpr float FixMs = 120.0f, AheadMs = 250.0f, LandMs = 200.0f, LandSpeed = 25.0f;

        constexpr void Start(const float (&pos)[3], const float (&velocity)[3], std::uint64_t now) {
            *this = Path {};
            Set(pos, velocity, now);
        }

        constexpr void Push(const float (&pos)[3], const float (&velocity)[3], std::uint64_t now) {
            float at[3] = {};
            At(now, at);
            Set(pos, velocity, now);
            for (int i = 0; i < 3; i++)
                m_Error[i] = at[i] - pos[i];
        }

        /* Hoe lang het laatste stuk duurt, hangt af van hoe ver de kopie nog is. */
        constexpr void Land(const float (&pos)[3], std::uint64_t now) {
            float at[3] = {};
            At(now, at);
            const float speed = Length(m_Velocity), go = speed > LandSpeed ? speed : LandSpeed;
            for (int i = 0; i < 3; i++) {
                m_Error[i] = at[i] - pos[i];
                m_Pos[i] = pos[i];
            }
            const float ms = Length(m_Error) * 1000.0f / go;
            m_LandMs = ms < 1.0f ? 1.0f : ms > LandMs ? LandMs : ms;
            m_Start = now;
        }

        constexpr void At(std::uint64_t now, float (&out)[3]) const {
            const float ms = static_cast<float>(now - m_Start);
            const float left = 1.0f - ms / (m_LandMs > 0.0f ? m_LandMs : FixMs);
            const float ahead = m_LandMs > 0.0f ? 0.0f : (ms < AheadMs ? ms : AheadMs) / 1000.0f;
            for (int i = 0; i < 3; i++)
                out[i] = m_Pos[i] + m_Velocity[i] * ahead + (left > 0.0f ? m_Error[i] * left : 0.0f);
        }

        constexpr bool Landed(std::uint64_t now) const { return m_LandMs > 0.0f && static_cast<float>(now - m_Start) >= m_LandMs; }

        /* Wereldmatrix : de schacht van het model ligt langs +Z (van -0,09 tot 0,86 m), de punt voorop. */
        constexpr void Matrix(std::uint64_t now, float (&m)[12]) const {
            float at[3] = {};
            At(now, at);
            const float speed = Length(m_Velocity);
            float z[3] = { 0.0f, 0.0f, 1.0f };
            if (speed > 0.01f)
                for (int i = 0; i < 3; i++)
                    z[i] = m_Velocity[i] / speed;
            const bool steep = z[1] > 0.99f || z[1] < -0.99f;
            float x[3] = { steep ? 1.0f : z[2], 0.0f, steep ? 0.0f : -z[0] };
            if (steep) { /* recht omhoog of omlaag : loodrecht op z houden */
                x[1] = -z[0] / z[1];
            }
            const float flat = Length(x);
            for (float& v : x)
                v /= flat;
            const float y[3] = { z[1] * x[2] - z[2] * x[1], z[2] * x[0] - z[0] * x[2], z[0] * x[1] - z[1] * x[0] };
            for (int r = 0; r < 3; r++) {
                m[r * 4] = x[r];
                m[r * 4 + 1] = y[r];
                m[r * 4 + 2] = z[r];
                m[r * 4 + 3] = at[r];
            }
        }

    private:
        constexpr void Set(const float (&pos)[3], const float (&velocity)[3], std::uint64_t now) {
            for (int i = 0; i < 3; i++) {
                m_Pos[i] = pos[i];
                m_Velocity[i] = velocity[i];
            }
            m_LandMs = 0.0f;
            m_Start = now;
        }

        float m_Pos[3] {}, m_Velocity[3] {}, m_Error[3] {};
        std::uint64_t m_Start = 0;
        float m_LandMs = 0.0f;
    };

}
