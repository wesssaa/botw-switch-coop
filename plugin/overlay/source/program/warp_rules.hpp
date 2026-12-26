#pragma once

#include "anim_state.hpp"

#include <cstdint>

/*
 * Waar en hoe je bij je vriend aankomt (wens 24-12-2026 : "teleporteren moet altijd kunnen, ook in de lucht"). Zonder spel te
 * testen : tools/test_warp_rules.cpp.
 */
namespace coop::warp_rules {

    enum class Landing {
        Wait,        /* nu niet : hij springt of landt net */
        Ground,      /* waar hij net liep, op de grond of in het water */
        LastGround,  /* waar hij net nog stond */
        Air,         /* naast hem in de lucht, het zweefdoek gaat vanzelf open en hij vliegt mee */
        Wall,        /* waar hij net klom, aan dezelfde wand : Link grijpt zich vanzelf vast */
    };

    constexpr bool OnFoot(std::uint8_t state) {
        return state == anim_state::Ground || state == anim_state::Guard || state == anim_state::Sneak
            || (state >= anim_state::Push && state <= anim_state::Scope); /* duwen, kou, dragen, mikken, rune... */
    }

    constexpr bool Riding(std::uint8_t state) {
        return state == anim_state::Horse || state == anim_state::Bike || state == anim_state::Wheelie;
    }

    constexpr bool Swimming(std::uint8_t state) {
        return state == anim_state::Swim || state == anim_state::SwimWait || state == anim_state::SwimDash;
    }

    /* Hij heeft iets onder zich waar wij ook terecht kunnen. */
    constexpr bool Solid(std::uint8_t state) {
        return OnFoot(state) || Riding(state) || Swimming(state) || state == anim_state::Surf || state == anim_state::Slide;
    }

    constexpr bool Climbing(std::uint8_t state) { return state == anim_state::Climb || state == anim_state::ClimbWait; }

    /* Los van de grond aankomen : de mod helpt tot het zweefdoek open is of Link hangt. */
    constexpr bool Aloft(Landing how) { return how == Landing::Air || how == Landing::Wall; }

    constexpr std::uint64_t SteadyMs = 500;       /* zo lang al op iets vasts */
    constexpr std::uint64_t AloftMs = 700;        /* zo lang los van de grond : geen gewoon sprongetje */
    constexpr float NearGroundM = 40.0f;          /* zo dichtbij is de plek waar hij net stond goed genoeg */
    constexpr float FarGroundM = 250.0f;          /* zonder zweefdoek mag het verder weg zijn */

    /* solidMs / aloftMs : hoe lang al (0 : niet). groundM : afstand tot waar hij laatst stond, < 0 : onbekend. */
    /* state : zijn houding. Klimt of zweeft hij, dan doen wij dat ook, hoe dicht de grond ook is (wens 25-12-2026). */
    constexpr Landing Choose(std::uint64_t solidMs, std::uint64_t aloftMs, float groundM, bool canGlide, std::uint8_t state) {
        if (solidMs >= SteadyMs)
            return Landing::Ground;
        if (aloftMs < AloftMs)
            return Landing::Wait;
        if (Climbing(state))
            return Landing::Wall;
        if (state == anim_state::Glide && canGlide)
            return Landing::Air;
        if (groundM >= 0.0f && groundM <= NearGroundM)
            return Landing::LastGround;
        if (canGlide)
            return Landing::Air;
        return groundM >= 0.0f && groundM <= FarGroundM ? Landing::LastGround : Landing::Wait;
    }

    /*
     * Kruimelspoor (melding 25-12-2026 : "soms teleporteer je in een muur, dat mag nooit kunnen"). Een plek achter de partner
     * verzinnen kan in een muur uitkomen. Hier staan alleen plekken waar hij zelf net was : daar past Link altijd. Is er geen
     * goede, dan geldt precies zijn eigen plek.
     */
    class Trail {
    public:
        enum Kind : std::uint8_t { Open, Solid, Wall };
        static constexpr int Max = 32;
        static constexpr float StepM = 0.3f, BreakM = 6.0f;     /* BreakM in een keer : hij teleporteerde, nieuw spoor */
        static constexpr float NearM = 0.9f, FarM = 3.5f;       /* precies op hem verbergt zijn pop */
        static constexpr float HeightM = 1.2f;

        constexpr void Add(const float pos[3], Kind kind, std::uint64_t now) {
            if (m_Count > 0) {
                const Crumb& last = At(0);
                const float d = Square(last.m_Pos, pos);
                if (d > BreakM * BreakM)
                    m_Count = 0;
                else if (d < StepM * StepM && last.m_Kind == kind)
                    return;
            }
            Crumb& c = m_Crumbs[m_Next];
            for (int i = 0; i < 3; i++)
                c.m_Pos[i] = pos[i];
            c.m_Kind = kind;
            c.m_Ms = now;
            m_Next = (m_Next + 1) % Max;
            m_Count = m_Count < Max ? m_Count + 1 : Max;
        }

        /* Nieuwste plek vlak bij `at`, hooguit maxAgeMs oud ; Open : elke soort is goed. nullptr : geen. */
        constexpr const float* Find(const float at[3], Kind kind, std::uint64_t now, std::uint64_t maxAgeMs) const {
            for (int i = 0; i < m_Count; i++) {
                const Crumb& c = At(i);
                if (now - c.m_Ms > maxAgeMs)
                    break;
                const float d = Square(c.m_Pos, at), up = c.m_Pos[1] - at[1];
                if ((kind == Open || c.m_Kind == kind) && d >= NearM * NearM && d <= FarM * FarM
                    && (kind != Solid || (up <= HeightM && up >= -HeightM)))
                    return c.m_Pos;
            }
            return nullptr;
        }

        constexpr void Clear() { m_Count = 0; }

    private:
        struct Crumb {
            float m_Pos[3] = {};
            std::uint64_t m_Ms = 0;
            Kind m_Kind = Open;
        };
        constexpr const Crumb& At(int back) const { return m_Crumbs[(m_Next + Max - 1 - back) % Max]; }
        static constexpr float Square(const float a[3], const float b[3]) {
            const float x = a[0] - b[0], y = a[1] - b[1], z = a[2] - b[2];
            return x * x + y * y + z * z;
        }
        Crumb m_Crumbs[Max] = {};
        int m_Next = 0, m_Count = 0;
    };

    /* Stick die Link in een richting over de grond stuurt (x, z ; lengte 1) bij deze kijkrichting van de camera. */
    struct Stick { int m_X, m_Y; };
    constexpr int StickFull = 32000, StickOwn = 9000;   /* vanaf StickOwn stuurt de speler zelf */
    constexpr Stick Toward(float x, float z, float cameraX, float cameraZ) {
        return { static_cast<int>((z * cameraX - x * cameraZ) * StickFull), static_cast<int>((x * cameraX + z * cameraZ) * StickFull) };
    }

    /* Knop die de mod even voor de speler indrukt : drie beelden wel, drie niet (in beelden, want bij een haperend spel valt een
       korte druk in tijd ertussenuit). first, en na SwapFrames om en om ook second : in het spel kunnen springen (X) en
       annuleren (B) omgewisseld zijn. */
    constexpr int SwapFrames = 60;
    constexpr std::uint64_t Tap(std::uint64_t first, std::uint64_t second, int frames) {
        if (frames % 6 >= 3)
            return 0;
        return frames >= SwapFrames && (frames / 6) % 2 != 0 ? second : first;
    }

}
