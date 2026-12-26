#pragma once

#include "anim_state.hpp"
#include "puppet_pose.hpp"

#include <cstdint>

/*
 * Wat er rond de pop gebeurt en niet zijn lijf is : gezicht (sleuf 1), huidkleur (sleuf 2), stof en spatten, en zijn stem.
 * Alles volgt uit de reeks die zijn lijf net speelt en uit zijn stand ; er is dus geen bericht voor nodig. Alleen vuur, stroom,
 * druipen en adem meldt de partner zelf (anim_state.cpp, NoteEffects). Kiezen gebeurt hier, zonder spel (tools/test_puppet_pose.cpp).
 */
namespace coop::puppet_look {

    /* Volgorde van champion_fx::Watched. */
    enum Fx : int { Fire, Shock, Wet, Breath, FxCount };

    struct Row { const char* m_Prefix; const char* m_Value; };

    constexpr bool Starts(const char* s, const char* prefix) {
        while (*prefix != '\0' && *s == *prefix)
            s++, prefix++;
        return *prefix == '\0';
    }
    /* Eerste rij waarvan het begin klopt ; nullptr als er geen is of als die rij niets wil. */
    template<int N>
    constexpr const char* Find(const Row (&rows)[N], const char* sequence) {
        for (const Row& r : rows)
            if (Starts(sequence, r.m_Prefix))
                return r.m_Value;
        return nullptr;
    }

    /* Zoals de Face*.bas van Link (FaceFreeze, FaceDamageL, FaceWaitDamage, FaceJumpStagger, FaceGuardBreak...). */
    constexpr Row Faces[] = {
        { "Dead", "FaceDead" }, { "SwimDead", "FaceDead" }, { "RideDead", "FaceDead" }, { "Frozen", "FacePainL" }, { "SneakFrozen", "FacePainL" }, { "SwimHit", "FacePain" }, { "Rolling", "FacePainL" },
        { "DamageL", "FacePainL" }, { "Damage", "FacePain" }, { "Down_", "FacePainL" }, { "GetUp", "FacePain" }, { "LandHard", "FacePain" }, { "Hurt", "FacePain" },
        { "HitUp", "FacePain" }, { "SneakHit", "FacePain" }, { "RideHit", "FacePain" }, { "BikeHit", "FacePain" }, { "Stagger", "FacePain" },
        { "SurfStagger", "FacePain" }, { "GuardBreak", "FacePanic" }, { "HorseCrash", "FacePanic" }, { "ClimbSlip", "FacePanic" },
        { "Unsteady", "FaceUnsteady" }, { "Cold", "FaceCold" }, { "Hot", "FaceHot" }, { "Tired", "FaceTired" },
        { "CookG", "FaceSmile" }, { "Sit", "FaceSmile" }, { "CookBad", "FaceTired" }, { "Eat", "FaceEat" },
        { "IdleYawn", "FaceYawn" }, { "IdleStretch", "FaceStretch" }, { "IdleFlex", "FaceFlex" }, { "SneakWipe", "FaceWipe" },
        { "Look", "FaceLook" }, { "TalkShy", "FaceShy" }, { "TalkWow", "FaceWow" }, { "TalkHello", "FaceSmile" }, { "TalkYes", "FaceSmile" },
        { "SelfCam", "FaceSmile" }, { "PhotoPose", "FaceSmile" }, { "HorseSoothe", "FaceSmile" }, { "HorseCalm", "FaceSmile" },
        { "Cut", "FaceBattle" }, { "Guard", "FaceBattle" }, { "Aim", "FaceBattle" }, { "Shot", "FaceBattle" }, { "Load", "FaceBattle" },
        { "Lock", "FaceBattle" }, { "Charge", "FaceBattle" }, { "Throw", "FaceBattle" }, { "Toss", "FaceBattle" }, { "Spin", "FaceBattle" },
        { "SneakAim", "FaceBattle" }, { "SneakShot", "FaceBattle" }, { "SurfSpin", "FaceBattle" }, { "Step", "FaceBattle" },
        { "BackJump", "FaceBattle" }, { "ZoraCut", "FaceBattle" },
        { "Dash", "FaceSerious" }, { "Climb", "FaceSerious" }, { "WallDash", "FaceSerious" }, { "Swim", "FaceSerious" }, { "Dive", "FaceSerious" },
        { "Jump", "FaceSerious" }, { "Lift", "FaceSerious" }, { "Push", "FaceSerious" }, { "HorseRodeo", "FaceSerious" }, { "HorseTop", "FaceSerious" },
    };
    constexpr const char* FaceFor(const char* sequence) {
        if (coop::puppet_pose::Same(sequence, "Get"))
            return "FaceGet"; /* niet GetUp */
        if (const char* const f = Find(Faces, sequence); f != nullptr && !coop::puppet_pose::Same(f, "FaceSerious"))
            return f;
        /* Slaan, richten of gooien in het zadel : HorseCut_S, BikeAim3. */
        for (const char* ride : { "Horse", "Bike" }) {
            const char* p = sequence;
            while (*ride != '\0' && *p == *ride)
                p++, ride++;
            if (const char* const f = *ride == '\0' ? Find(Faces, p) : nullptr; f != nullptr && coop::puppet_pose::Same(f, "FaceBattle"))
                return f;
        }
        /* Surfend met de boog : Surf_Shot. */
        for (const char* p = sequence; *p != '\0'; p++)
            if (p[0] == '_' && (p[1] == 'A' || p[1] == 'C' || (p[1] == 'S' && p[2] == 'h')))
                return "FaceBattle";
        const char* const f = Find(Faces, sequence);
        return f != nullptr ? f : "FaceNormal";
    }
    /* Een keer afgespeeld : opnieuw beginnen als de beweging opnieuw begint (nog een klap). De rest knippert door. */
    constexpr bool Once(const char* face) {
        for (const char* loop : { "FaceNormal", "FaceBattle", "FaceSerious", "FaceSmile", "FaceCold", "FaceHot", "FaceTired" })
            if (coop::puppet_pose::Same(face, loop))
                return false;
        return true;
    }

    constexpr const char* SkinFor(std::uint8_t state) {
        return state == coop::anim_state::Cold || state == coop::anim_state::Frozen ? "SkinCold" : "SkinNormal";
    }

    /* Stof, spat of vonk als een beweging begint (sleutels van ELink Player_GameRom). Sommige sleutels kiezen op een waarde die alleen
       de echte Link bijhoudt (Sweat_ClimbJump : hoek van de wand, ReactionWater_In : valsnelheid) ; daar noemen wij de keuze zelf. */
    constexpr Row Puffs[] = {
        { "Jump", "Jump" }, { "LandHardUp", nullptr }, { "LandHard", "FallLandDamage" }, { "Land", "FallLand" }, { "CutLand", "FallLand" },
        { "CutFallLand", "FallLand" }, { "BackJumpEd", "FallLand" }, { "Brake", "Brake" }, { "StepEd", nullptr }, { "Step", "SideStep" },
        { "ClimbSlip", "Slip" }, { "ClimbJump", "Sweat_ClimbJump_00" }, { "SwimSpin", "SwimAttack" }, { "WaterfallJump", "Waterfall_Jump" },
        { "Unfreeze", "Frozen_End" }, { "SneakThaw", "Frozen_End" }, { "CutCharge_L", "Kaitengiri_1_L" }, { "CutCharge_P", nullptr }, { "CutCharge", "Kaitengiri_1" },
    };
    /* Loopt zolang de beweging loopt. */
    constexpr Row Trails[] = {
        { "Frozen", "Frozen" }, { "SneakFrozen", "Frozen" }, { "SwimDash", "SwimDash" }, { "WaterfallJump", nullptr }, { "Waterfall", "Waterfall_Up" }, { "GlideO", nullptr },
        { "Glide", "ParashawlGlide" }, { "SurfAir", nullptr }, { "SurfL", "ShieldSurf" }, { "SurfR", "ShieldSurf" }, { "Surf_", "ShieldSurf" },
        { "Push", "Sweat_Push" },
    };
    constexpr const char* TrailFor(const char* sequence) {
        if (coop::puppet_pose::Same(sequence, "SurfLand"))
            return nullptr;
        return coop::puppet_pose::Same(sequence, "Surf") ? "ShieldSurf" : Find(Trails, sequence);
    }
    constexpr bool InWater(std::uint8_t state) {
        return state == coop::anim_state::Swim || state == coop::anim_state::SwimWait || state == coop::anim_state::SwimDash;
    }

    /* Stem van Link (SLink GameROMPlayer), uit de .bas van dezelfde beweging. De pop is stom zolang zijn pakket geen SLink heeft
       (build_puppet.py --experimental-player-audio) : dan doet dit niets. */
    constexpr Row Voices[] = {
        { "Dead", "PV314" }, { "DamageS", "PV300" }, { "DamageM", "PV301" }, { "DamageL", "PV302" }, { "HitUp", "PV300" }, { "RideHit", "PV300" },
        { "BikeHit", "PV300" }, { "SneakHit", "PV300" }, { "GetUp", "PV316" }, { "LandHardUp", nullptr }, { "LandHard", "PV317" }, { "Stagger", "PV324" },
        { "Frozen", "PV305" }, { "SneakFrozen", "PV305" }, { "SwimHit", "PV300" }, { "BackJumpEd", nullptr }, { "BackJump", "PV103" }, { "StepEd", nullptr }, { "Step", "PV102" }, { "GuardJust", "PV201" },
        { "GuardBreak", "PV204" }, { "CutS1", "PV000" }, { "CutS2", "PV002" }, { "CutS3", "PV004" }, { "CutSF", "PV001" }, { "CutJustEnd_", nullptr }, { "CutJustEnd", "PV001" }, { "CutCharge", "PV007" },
        { "SwimSpin", "PV022" }, { "Toss", "PV020" }, { "ClimbJump", "PV419" }, { "ClimbSlip", "PV414" }, { "LiftUp", "PV425" }, { "LiftThrow", "PV426" },
        { "SurfOn", "PV432" }, { "SurfJump", "PV441" }, { "SurfSpin", "PV440" }, { "HorseSpur", "PV501" }, { "HorseSoothe", "PV505" }, { "Dive", "PV422" },
    };

    /* Spat als hij het water in gaat, met de grenzen van het spel : drop in m per beeld van 1/30 s, omlaag is min. Wie erin loopt spat niet. */
    constexpr const char* SplashFor(float drop) {
        return drop < -0.3f ? "\u6c34\u98db\u6cab_\u901a\u5e38_\u5927_\u305d\u306e\u4ed6\u30b7\u30fc\u30f3"    /* spat, gewoon, groot, overige plekken */
            : drop < -0.08f ? "\u6c34\u98db\u6cab_\u901a\u5e38_\u4e2d_\u305d\u306e\u4ed6\u30b7\u30fc\u30f3" /* middel */
            : nullptr;
    }

    /* De partner meldt dat dit effect op hem loopt ; het blijft holdMs staan. Netwerkdraad of spelthread. */
    void Receive(int fx, int holdMs);
    /* De partner deelt een klap met een schokgolf uit (code van shock.hpp). Netwerkdraad. */
    void ReceiveShock(unsigned code);
    /* Zijn wapen is een trap verder opgeladen. Netwerkdraad. */
    void ReceiveFlash();

    /* Elk beeld dat de pop leeft, na de keuze van zijn reeks. played : die begon dit beeld. */
    void OnFrame(std::uintptr_t actor, std::uint32_t id, const char* sequence, bool played, std::uint8_t state);

}
