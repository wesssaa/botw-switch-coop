#pragma once
/*
 * Zwaar geraakt : de pop valt, ligt en staat op (26-12-2026).
 * Link valt in het spel door zijn lichaam te draaien ; Nml_Damage_L_* zelf eindigt opgerold. Nml_Damage_L_*_Standup begint
 * wel echt liggend (heup 0,11 tot 0,24 m boven de grond, gemeten in Player_Animation). Daarom : de wankel van DamageM,
 * waarbij de mod de pop om zijn heup kantelt tot hij ligt, dan Down_* (het eerste beeld van opstaan). In de vier beelden
 * waarin het spel van de ene naar de andere houding overvloeit gaat de kanteling even hard terug : hij blijft gewoon liggen.
 * Richtingen als HitDirection : klap van 0 voor (valt op zijn rug), 1 achter (op zijn buik), 2 links, 3 rechts (op zijn zij).
 */
namespace coop::puppet_fall {

    /* Eerst kantelen (graden, in de valrichting), dan schuiven (m) : omhoog en in de valrichting. */
    struct Lean {
        float m_Degrees = 0.0f, m_Up = 0.0f, m_Along = 0.0f;
    };
    /* Plek van de heup : boven de voeten en in de valrichting. */
    struct Hip {
        float m_Up, m_Along;
    };

    constexpr int DelayMs = 100, FallMs = 450, MorphMs = 133, LieMs = 2200, UpMs = 1500, DeadUpMs = 900;
    constexpr Hip Standing { 0.80f, 0.15f };                                                    /* Nml_Damage_M_*, beeld 10 tot 17 */
    constexpr Hip Lying[4] = { { 0.11f, 0.18f }, { 0.24f, 0.03f }, { 0.19f, 0.37f }, { 0.19f, 0.37f } }; /* _Standup, beeld 0 */
    constexpr Hip Dead { 0.57f, -0.51f };                                                       /* Nml_Die, laatste beeld */

    constexpr float Clamp01(float t) { return t < 0.0f ? 0.0f : t > 1.0f ? 1.0f : t; }
    constexpr float Mix(float a, float b, float t) { return a + (b - a) * t; }
    constexpr Hip Mix(Hip a, Hip b, float t) { return { Mix(a.m_Up, b.m_Up, t), Mix(a.m_Along, b.m_Along, t) }; }
    constexpr float Sin(float degrees) { return __builtin_sinf(degrees * 3.14159265f / 180.0f); }
    constexpr float Cos(float degrees) { return __builtin_cosf(degrees * 3.14159265f / 180.0f); }

    /* Waar de heup uit de clip terechtkomt als het lichaam om de voeten kantelt. */
    constexpr Hip Turned(Hip h, float degrees) {
        const float c = Cos(degrees), s = Sin(degrees);
        return { h.m_Up * c - h.m_Along * s, h.m_Up * s + h.m_Along * c };
    }
    /* De verschuiving waarmee de heup op want uitkomt. */
    constexpr Lean Bring(Hip clip, float degrees, Hip want) {
        const Hip at = Turned(clip, degrees);
        return { degrees, want.m_Up - at.m_Up, want.m_Along - at.m_Along };
    }

    /* ms sinds de klap : hij gaat steeds sneller naar de grond. */
    constexpr Lean Falling(int ms, int direction) {
        const float t = Clamp01(static_cast<float>(ms - DelayMs) / static_cast<float>(FallMs));
        return Bring(Standing, 90.0f * t * t, Mix(Standing, Lying[direction], t * t));
    }
    /* Dood, en de wachttijd is om : blijft hij liggen ? Ja zolang zijn eigen spel nog 0 levens meldt (-1 : nog niets gemeld),
       hoogstens een minuut na zijn dood. */
    constexpr bool StaysDead(int life, unsigned long long msDead) { return life == 0 && msDead < 60000; }
    constexpr bool Landed(int ms) { return ms >= DelayMs + FallMs; }
    /* ms sinds Down_* begon. */
    constexpr Lean Settling(int ms, int direction) {
        const float t = Clamp01(static_cast<float>(ms) / static_cast<float>(MorphMs));
        return Bring(Mix(Standing, Lying[direction], t), 90.0f * (1.0f - t), Lying[direction]);
    }
    /* Uit de dood (achterover, from graden) : ms sinds GetUp_F begon. Zijn heup ligt dan achter zijn voeten en schuift bij. */
    constexpr Lean Reviving(int ms, float from) {
        const float t = Clamp01(static_cast<float>(ms) / static_cast<float>(MorphMs));
        const float slide = Clamp01(static_cast<float>(ms) / static_cast<float>(DeadUpMs));
        const Hip began = Turned(Dead, from);
        return Bring(Mix(Dead, Lying[0], t), from * (1.0f - t),
            { Mix(began.m_Up, Lying[0].m_Up, t), Mix(began.m_Along, Lying[0].m_Along, slide * slide * (3.0f - 2.0f * slide)) });
    }
    /* Er komt iets anders tussen : in vier beelden weer recht. */
    constexpr Lean Letting(int ms, Lean from) {
        const float t = Clamp01(static_cast<float>(ms) / static_cast<float>(MorphMs));
        return { Mix(from.m_Degrees, 0.0f, t), Mix(from.m_Up, 0.0f, t), Mix(from.m_Along, 0.0f, t) };
    }

    /* Draait de 3x4 van mtx (kolommen : links, boven, voor, plek) en schuift hem. */
    constexpr void Apply(float* mtx, Lean lean, int direction) {
        if (lean.m_Degrees == 0.0f && lean.m_Up == 0.0f && lean.m_Along == 0.0f)
            return;
        const int axis = direction < 2 ? 2 : 0;
        const float sign = direction == 0 || direction == 2 ? -1.0f : 1.0f; /* van voor : naar achteren ; van links : naar rechts */
        const float c = Cos(lean.m_Degrees), s = Sin(lean.m_Degrees);
        for (int row = 0; row < 3; row++) {
            const float up = mtx[row * 4 + 1], along = mtx[row * 4 + axis] * sign;
            mtx[row * 4 + 1] = c * up + s * along;
            mtx[row * 4 + axis] = (c * along - s * up) * sign;
            mtx[row * 4 + 3] += lean.m_Up * up + lean.m_Along * along;
        }
    }
}
