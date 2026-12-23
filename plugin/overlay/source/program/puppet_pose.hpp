#pragma once

#include "anim_state.hpp"

#include <cstddef>
#include <cstdint>
#include <initializer_list>

/*
 * Welke reeks de pop van de partner speelt bij zijn gemelde stand, zijn beweging en wat hij in de hand heeft (nl.7.11).
 * De pop heeft een enkele sleuf voor het hele lijf ; benen en bovenlijf samen staan daarom als aparte reeksen in zijn
 * pakket (tools/build_puppet.py : STANCES, SHOTS, AIMED, HELD en RIDING). Naam = basis + staart. Alleen rekenen, geen spel :
 * tools/test_puppet_pose.cpp en tools/test_puppet_names.py controleren dit.
 */
namespace coop::puppet_pose {

    using namespace coop::anim_state;

    /* Grenzen in m/s (keuze, zie remote_actor.cpp). */
    constexpr float Still = 0.5f, WalkMax = 2.8f, RunMax = 6.5f, SneakWalkMax = 1.8f;

    struct Input {
        std::uint8_t m_State = Ground;
        std::uint8_t m_Hold = HoldNone;
        std::uint8_t m_Melee = HoldNone;  /* laatste wapen in de hand (HoldSword..HoldSpear) */
        bool m_Shot = false;              /* net geschoten */
        bool m_Drawing = false;           /* boog net gespannen, ook als de stand dat nog niet zegt */
        float m_Flat = 0.0f, m_Vy = 0.0f;
        float m_Forward = 0.0f, m_Left = 0.0f; /* beweging t.o.v. zijn kijkrichting (alleen de verhouding telt) */
    };

    struct Pose {
        const char* m_Base = nullptr;
        const char* m_Mid = "";
        const char* m_Tail = "";
    };

    constexpr float Abs(float v) { return v < 0.0f ? -v : v; }

    constexpr const char* HoldTail(std::uint8_t hold) {
        switch (hold) {
            case HoldSword: return "_S";
            case HoldLsword: return "_L";
            case HoldSpear: return "_P";
            case HoldBow: return "_B";
            default: return "";
        }
    }
    /* Zonder bekend wapen : zwaard. */
    constexpr const char* MeleeTail(std::uint8_t melee) { return melee == HoldLsword ? "_L" : melee == HoldSpear ? "_P" : "_S"; }

    /* Benen terwijl hij naar zijn doel blijft kijken. run : ook rennen (opladen kent alleen lopen). */
    constexpr const char* AimedLegs(const Input& in, bool run = true) {
        if (in.m_Flat < Still)
            return "";
        const bool fast = run && in.m_Flat >= WalkMax;
        if (Abs(in.m_Left) > Abs(in.m_Forward))
            return in.m_Left > 0.0f ? (fast ? "RL" : "WL") : (fast ? "RR" : "WR");
        return in.m_Forward < 0.0f ? (fast ? "RB" : "WB") : (fast ? "RF" : "WF");
    }
    /* Benen die gewoon vooruit lopen (dragen, fluiten, verrekijker, eenmalige bewegingen). */
    constexpr const char* PlainLegs(float flat) { return flat < Still ? "" : flat < WalkMax ? "Walk" : "Run"; }

    constexpr const char* HorseGait(float flat) {
        /* drempels tussen de snelheden van de gangen (schatting) ; horse.cpp volgt deze keuze */
        return flat < 0.5f ? "HorseWait" : flat < 3.6f ? "HorseG1" : flat < 8.0f ? "HorseG2" : flat < 12.3f ? "HorseG3" : "HorseTop";
    }
    constexpr const char* BikeGait(float flat) { return flat < 0.5f ? "BikeWait" : flat < 18.0f ? "BikeMove" : "BikeTop"; }

    constexpr bool Riding(std::uint8_t state) { return state == Horse || state == Bike || state == Wheelie; }
    /* Hangt, zwemt, zweeft, valt of surft : een wankel van een staande Link past daar niet. */
    constexpr bool OffFeet(std::uint8_t state) {
        return (state >= Climb && state <= Surf) || (state >= SurfAir && state <= LadderWait) || state == Waterfall || state == SandSeal;
    }

    /* Houding zonder keuze op de snelheid : dezelfde naam als de stand. */
    constexpr const char* FixedSequence(std::uint8_t state) {
        switch (state) {
            case ClimbWait: return "ClimbWait";
            case Swim: return "Swim";
            case SwimWait: return "SwimWait";
            case SwimDash: return "SwimDash";
            case Glide: return "Glide";
            case Fall: return "Fall";
            case Surf: return "Surf";
            case Wheelie: return "BikeWheelie";
            case Slide: return "Slide";
            case SurfAir: return "SurfAir";
            case LadderDown: return "LadderDown";
            case LadderWait: return "LadderWait";
            case Push: return "Push";
            case Cold: return "Cold";
            case Hot: return "Hot";
            case Tired: return "Tired";
            case Frozen: return "Frozen";
            case Spin: return "Spin";
            case Talk: return "Talk";
            case Hurt: return "Hurt";
            case Unsteady: return "Unsteady";
            case SelfCam: return "SelfCam";
            case PadLook: return "PadLook";
            case PadPicture: return "PadPicture";
            case PadSet: return "PadSet";
            case Waterfall: return "Waterfall";
            case SandSeal: return "Seal";
            default: return nullptr;
        }
    }

    constexpr Pose Choose(const Input& in) {
        const std::uint8_t s = in.m_State;
        if (s == Horse || s == Bike) {
            const char* act = in.m_Shot ? "_Shot" : in.m_Hold == HoldRideAim || in.m_Drawing ? "_Aim"
                : in.m_Hold == HoldRideWhistle ? "_Whistle" : "";
            if (s == Horse && *act == '\0' && in.m_Flat >= Still && in.m_Forward < -0.5f)
                return { "HorseBack" };
            return { s == Horse ? HorseGait(in.m_Flat) : BikeGait(in.m_Flat), act };
        }
        /* Boog : ook als hij tussen twee berichten al gespannen en geschoten heeft. */
        if (s == SneakAim || (s == Sneak && (in.m_Shot || in.m_Drawing)))
            return { in.m_Shot ? "SneakShot" : in.m_Flat < 0.3f ? "SneakAim" : "SneakAimWalk" };
        if (s == Aim || ((in.m_Shot || in.m_Drawing) && (s == Ground || s == Guard || s == Lock || s == Fall))) {
            if (in.m_Hold == HoldAirAim || s == Fall || in.m_Vy < -2.0f)
                return { in.m_Shot ? "ShotAir" : "AimAir" };
            return { in.m_Shot ? "Shot" : "Aim", AimedLegs(in) };
        }
        if (const char* fixed = FixedSequence(s))
            return { fixed };
        switch (s) {
            case Climb:
                if (Abs(in.m_Left) * in.m_Flat > Abs(in.m_Vy) && in.m_Flat > 0.15f && Abs(in.m_Left) > 0.5f)
                    return { in.m_Left > 0.0f ? "ClimbL" : "ClimbR" };
                return { in.m_Vy < -0.1f ? "ClimbD" : "Climb" };
            case Guard: return { "Guard", AimedLegs(in) };
            case RuneReady: return { "Rune", AimedLegs(in) };
            case RuneMagnesis: return { "Magnesis", AimedLegs(in) };
            case Lock: return { "Lock", HoldTail(in.m_Hold), AimedLegs(in) };
            case Charging: return { "Charge", MeleeTail(in.m_Melee), AimedLegs(in, false) };
            case ThrowAim: return { "Throw", MeleeTail(in.m_Melee), PlainLegs(in.m_Flat) };
            case Carry: return { "Carry", PlainLegs(in.m_Flat) };
            case CarryBomb: return { "CarryBomb", PlainLegs(in.m_Flat) };
            case CarryItem: return { "CarryItem", PlainLegs(in.m_Flat) };
            case CarryBarrel: return { "CarryBarrel", PlainLegs(in.m_Flat) };
            case CarryPot: return { "CarryPot", PlainLegs(in.m_Flat) };
            case Scope: return { "Scope", PlainLegs(in.m_Flat) };
            case Whistle: return { "Whistle", in.m_Flat >= RunMax ? "Dash" : PlainLegs(in.m_Flat) };
            case SneakWhistle: return { "SneakWhistle", in.m_Flat < 0.3f ? "" : "Walk" };
            case Sneak: return { in.m_Flat < 0.3f ? "SneakWait" : in.m_Flat < SneakWalkMax ? "Sneak" : "SneakRun", HoldTail(in.m_Hold) };
            default: break;
        }
        if (in.m_Vy < -6.0f)
            return { "Fall" };
        return { in.m_Flat < Still ? "Wait" : in.m_Flat < WalkMax ? "Walk" : in.m_Flat < RunMax ? "Run" : "Dash", HoldTail(in.m_Hold) };
    }

    /* Rijden met een slag : naam bij de gang van het paard of de motor. */
    constexpr const char* RideCut(std::uint8_t melee) { return melee == HoldLsword ? "_CutL" : melee == HoldSpear ? "_CutP" : "_CutS"; }

    constexpr bool Same(const char* a, const char* b) {
        while (*a != '\0' && *a == *b)
            a++, b++;
        return *a == *b;
    }

    /* Slagen met een eigen vorm per wapen ; de rest heeft alleen die van het zwaard. */
    struct CutVariant { const char* m_Name; bool m_Lsword; };
    constexpr CutVariant WeaponCuts[] = {
        { "CutS1", true }, { "CutS2", false }, { "CutS3", false }, { "CutSF", true }, { "CutDash", true }, { "CutFall", true },
        { "CutJump", true }, { "CutLand", true }, { "CutFallLand", true }, { "CutCharge", true }, { "CutRush", true },
        { "CutNinja", true }, { "CutJust", true },
    };
    constexpr const char* CutTail(const char* sequence, std::uint8_t melee) {
        if (melee == HoldLsword && Same(sequence, "Catch"))
            return "_L";
        for (const CutVariant& c : WeaponCuts)
            if (Same(sequence, c.m_Name))
                return melee == HoldSpear ? "_P" : melee == HoldLsword && c.m_Lsword ? "_L" : "";
        return "";
    }

    /*
     * Kant van op- en afstappen, uit de plek van Links heup (Skl_Root) t.o.v. zijn plek (x = links, y = omhoog, z = voor).
     * Gemeten in de clips : hij begint 0,87 m opzij (Rideon_*_L90 en R90), schuin voor (45), 1,9 m ervoor of 1,6 m erachter ; het
     * spel loopt er in 4 tot 6 beelden naartoe, dus alleen de verhouding telt. 0 = nog niet te zien.
     */
    constexpr std::uint8_t RideOnCode(float x, float z, bool bike) {
        const float side = Abs(x), along = Abs(z);
        if (side < 0.08f && along < 0.30f) /* gehurkt aansluipen zet de heup zelf al 0,25 m naar achteren */
            return 0;
        if (side < 0.5f * along) {
            if (z < 0.0f)
                return bike ? ActBikeOnB : ActRideOnB;
            return bike ? ActBikeOnL : ActRideOnF; /* geen motorclip van voren */
        }
        if (bike)
            return x > 0.0f ? ActBikeOnL : ActBikeOnR;
        if (z > 0.4f * side)
            return x > 0.0f ? ActRideOnLF : ActRideOnRF;
        return x > 0.0f ? ActRideOnL : ActRideOnR;
    }
    /* Afstappen : opzij, of naar achteren (tijdens het rijden) : dan gaat de heup eerst recht omhoog. */
    constexpr std::uint8_t RideOffCode(float x, float y, bool bike) {
        if (Abs(x) > 0.06f)
            return x > 0.0f ? (bike ? ActBikeOffL : ActRideOffL) : (bike ? ActBikeOffR : ActRideOffR);
        const float up = y > 1.5f ? y - 2.07f : y; /* de clip telt vanaf de grond ; het spel haalt dat er normaal af */
        return !bike && up > 0.40f ? ActRideOffB : 0;
    }
    constexpr bool StepsOn(std::uint8_t code) { return code >= ActRideOnL && code <= ActBikeOnU; }
    constexpr bool StepsOff(std::uint8_t code) { return code >= ActRideOffL && code <= ActBikeOffR; }

    /* Volgende actie uit de rij : pas na genoeg tijd voor de vorige, tenzij hij geraakt wordt, doodgaat of opstaat. */
    constexpr bool Urgent(std::uint8_t code) { return code >= 12 && code <= 17; }
    constexpr bool NextActionReady(std::uint8_t code, std::uint64_t sinceMs, std::uint64_t sinceFrames) {
        return Urgent(code) || (sinceMs >= 100 && sinceFrames >= 2);
    }

    /* Voegt basis, midden en staart samen ; vals als het niet past. */
    constexpr bool Join(char* out, std::size_t size, const Pose& p) {
        std::size_t n = 0;
        for (const char* part : { p.m_Base, p.m_Mid, p.m_Tail })
            for (; part != nullptr && *part != '\0'; part++) {
                if (n + 1 >= size)
                    return false;
                out[n++] = *part;
            }
        out[n] = '\0';
        return n != 0;
    }

}
