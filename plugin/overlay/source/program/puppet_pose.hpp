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
        bool m_Burning = false;           /* het wapen in zijn hand brandt (fakkel, houten knuppel) */
        bool m_Shot = false;              /* net geschoten */
        bool m_Drawing = false;           /* boog net gespannen, ook als de stand dat nog niet zegt */
        bool m_Loading = false;           /* pakt een nieuwe pijl */
        float m_Flat = 0.0f, m_Vy = 0.0f;
        float m_Forward = 0.0f, m_Left = 0.0f; /* beweging t.o.v. zijn kijkrichting (alleen de verhouding telt) */
        int m_Lean = 0;                   /* draait : 1 naar links, -1 naar rechts (Lean) */
        int m_Curve = 0;                  /* idem voor wie rent (Curve) : pas bij een echte bocht */
        int m_Slope = 0;                  /* loopt een helling op (1) of af (-1) (Slope) */
        int m_Rise = 0;                   /* Magnesis : het voorwerp hangt hoog (1) of laag (-1) (Rise) */
        bool m_Low = false;               /* hurkte toen hij bevroor */
        int m_Pitch = 0;                  /* boog omhoog (1, 2) of omlaag (-1, -2) (BowPitch) */
        int m_Aim = 0;                    /* rijdend richten : 0 = recht vooruit, dan om de 30 graden linksom (AimSector) */
    };

    constexpr bool Same(const char* a, const char* b) {
        while (*a != '\0' && *a == *b)
            a++, b++;
        return *a == *b;
    }

    constexpr float Abs(float v) { return v < 0.0f ? -v : v; }

    /*
     * Bocht en helling hebben een ruimere grens om eruit te gaan dan om erin te komen : anders wisselt de pop bij elke kleine
     * stuurbeweging of hobbel van reeks. turn in rad/s, links positief. Grenzen zijn een keuze.
     */
    constexpr int Hysteresis(int before, float v, float in, float out) {
        return v > (before > 0 ? out : in) ? 1 : v < -(before < 0 ? out : in) ? -1 : 0;
    }
    constexpr int Lean(int before, float turn) { return Hysteresis(before, turn, 0.45f, 0.2f); }
    constexpr int Curve(int before, float turn) { return Hysteresis(before, turn, 1.2f, 0.6f); }
    constexpr int Slope(int before, float flat, float vy) {
        return flat < 0.8f || Abs(vy) > 1.6f * flat ? 0 : Hysteresis(before, vy / flat, 0.45f, 0.3f); /* steiler : hij springt of valt */
    }

    /* Hoe steil hij naar zijn Magnesis-voorwerp wijst (sinus van de hoek). */
    constexpr int Rise(int before, float up) { return Hysteresis(before, up, 0.4f, 0.25f); }

    struct Pose {
        const char* m_Base = nullptr;
        const char* m_Mid = "";
        const char* m_Tail = "";
        const char* m_End = "";
    };

    constexpr const char* HoldTail(std::uint8_t hold) {
        switch (hold) {
            case HoldSword: return "_S";
            case HoldLsword: return "_L";
            case HoldSpear: return "_P";
            case HoldBow: return "_B";
            default: return "";
        }
    }
    /* Gewoon staan, lopen en sluipen : een brandende fakkel gaat omhoog. Een brandend tweehandig wapen of speer ook, maar daar zijn
       geen bochten, hellingen en opzij van. */
    constexpr bool BigTorch(const Input& in) { return in.m_Burning && (in.m_Hold == HoldLsword || in.m_Hold == HoldSpear); }
    constexpr const char* HeldTail(const Input& in, bool ahead = true) {
        if (ahead && BigTorch(in))
            return in.m_Hold == HoldLsword ? "_FL" : "_FP";
        return in.m_Burning && in.m_Hold == HoldSword ? "_F" : HoldTail(in.m_Hold);
    }
    /* Wat hij boven zijn hoofd draagt, en dan alles wat hij in de lucht in zijn handen kan hebben : die armen blijven staan terwijl
       zijn benen springen, vallen of neerkomen (Player_Jump.bas en Fall.bas). */
    constexpr const char* CarryTail(std::uint8_t state) {
        return state == Carry ? "_HR" : state == CarryBomb ? "_HB" : state == CarryBarrel ? "_HT" : state == CarryPot ? "_HP" : "";
    }
    constexpr const char* AirTail(const Input& in) {
        const char* const carried = CarryTail(in.m_State);
        return *carried != '\0' ? carried : HeldTail(in);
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
    /* Idem, en op de plek draaien : anders gleden zijn voeten rond. */
    constexpr const char* TurningLegs(const Input& in) {
        return in.m_Flat >= Still ? AimedLegs(in) : in.m_Lean > 0 ? "TL" : in.m_Lean < 0 ? "TR" : "";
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
        return (state >= Climb && state <= Surf) || (state >= SurfAir && state <= LadderWait) || state == Waterfall || state == SandSeal || state == TreeTop
            || state == ZoraRide;
    }

    /* Houding zonder keuze op de snelheid : dezelfde naam als de stand. */
    constexpr const char* FixedSequence(std::uint8_t state) {
        switch (state) { /* zweven, zwemmen, surfen, de zandrob en de wheelie : eerst Choose */
            case ClimbWait: return "ClimbWait";
            case SwimWait: return "SwimWait";
            case SwimDash: return "SwimDash";
            case Slide: return "Slide";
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
            case TreeTop: return "TreeTop";
            case ZoraRide: return "ZoraRide";
            case SitFire: return "Sit";
            default: return nullptr;
        }
    }

    constexpr const char* Side(int lean) { return lean > 0 ? "L" : lean < 0 ? "R" : ""; }

    /* Motor zonder actie : bochten, omdraaien op de plek, slip, schuin glijden, gas geven, wheelie ; met of zonder wapen in de hand. */
    constexpr Pose BikePose(const Input& in) {
        const char* const tail = HoldTail(in.m_Hold);
        if (in.m_State == Wheelie)
            return { "BikeWheelie", Side(in.m_Lean), tail };
        if (in.m_Hold == HoldRideDrift)
            return { "BikeDrift", in.m_Lean < 0 ? "R" : "L" };
        if (in.m_Hold == HoldRideSlide)
            return { "BikeSlide", Side(in.m_Lean) };
        if (in.m_Hold == HoldRideBoost && in.m_Flat < 2.0f)
            return { "BikeBoost" };
        if (in.m_Lean != 0 && in.m_Flat < 2.0f)
            return { "BikeTurn", Side(in.m_Lean), tail };
        return { BikeGait(in.m_Flat), in.m_Flat < 2.0f ? "" : Side(in.m_Lean), tail };
    }

    /*
     * Richten in het zadel : zijn onderlijf draait mee met de boog. De hoek staat niet in een bericht ; de boog zelf wel (WPN, plek
     * t.o.v. zijn eigen plek : x links, y omhoog, z voor). Bij recht vooruit staat die 18 graden naar rechts en op ruim een halve meter
     * van zijn midden (clips Bow_Attack_*_Draw_Lower_F en _B met Bow_Attack_Charge). before : vorige keuze ; de grens ligt 5 graden
     * verder dan het midden, anders wisselt hij heen en weer. Op zijn rug of nog onderweg : geen nieuwe keuze.
     */
    constexpr int AimSectors = 12;
    constexpr bool BowDrawnAt(float x, float y, float z) { return y > 0.2f && x * x + z * z > 0.4f * 0.4f; }
    constexpr int AimSector(int before, float bowDegrees) {
        const auto turned = [](float d) {
            while (d < -180.0f)
                d += 360.0f;
            while (d >= 180.0f)
                d -= 360.0f;
            return d;
        };
        const float aim = turned(bowDegrees + 18.0f);
        if (before >= 0 && before < AimSectors && Abs(turned(aim - 30.0f * static_cast<float>(before))) <= 20.0f)
            return before;
        const int sector = static_cast<int>((aim + 360.0f + 15.0f) / 30.0f);
        return sector % AimSectors;
    }
    /*
     * Boog omhoog en omlaag. Het spel buigt daarvoor zijn rug ; geen bericht zegt hoeveel, maar de boog zelf wijst erheen (de min-x-as van
     * Weapon_L ; bij recht vooruit 7 graden omhoog en 4 naar rechts, clip Bow_Attack_Charge). De pop heeft vaste hoeken : te voet stil 22 en
     * 48 graden, lopend en rijdend 32 (build_puppet.py, AIM_KNOTS). Ruimer eruit dan erin, zoals hierboven.
     */
    constexpr float BowLevel = 7.0f, BowAxisRight = 4.0f;
    constexpr int BowPitch(int before, float degrees) {
        const float up = degrees - BowLevel, size = Abs(up);
        const bool same = before != 0 && (before > 0) == (up > 0.0f);
        const int deep = same ? (before > 0 ? before : -before) : 0;
        const int level = size > (deep >= 2 ? 31.0f : 36.0f) ? 2 : size > (deep >= 1 ? 9.0f : 14.0f) ? 1 : 0;
        return up > 0.0f ? level : -level;
    }
    /* near : de reeksen met vier hoeken. */
    constexpr Pose Pitched(Pose p, const Input& in, bool near) {
        if (in.m_Pitch != 0)
            p.m_End = in.m_Pitch > 0 ? (!near ? "_U" : in.m_Pitch > 1 ? "_U2" : "_U1") : (!near ? "_D" : in.m_Pitch < -1 ? "_D2" : "_D1");
        return p;
    }

    constexpr const char* AimNumbers[AimSectors] = { "0", "1", "2", "3", "4", "5", "6", "7", "8", "9", "10", "11" };

    /* Te paard of op de motor. */
    constexpr Pose RidePose(const Input& in) {
        const bool horse = in.m_State == Horse;
        if (in.m_Shot || in.m_Drawing || in.m_Hold == HoldRideAim)
            return Pitched({ horse ? "Horse" : "Bike", in.m_Shot && in.m_Pitch == 0 ? "Shot" : "Aim", AimNumbers[in.m_Aim >= 0 && in.m_Aim < AimSectors ? in.m_Aim : 0] }, in, false);
        if (in.m_Hold == HoldRideCharge)
            return { horse ? "HorseCharge" : "BikeCharge", horse ? "" : Side(in.m_Lean), MeleeTail(in.m_Melee) };
        if (in.m_Hold == HoldRideThrow)
            return { horse ? "Horse" : "Bike", "Throw", MeleeTail(in.m_Melee) };
        if (in.m_Hold == HoldRideWhistle && in.m_State != Wheelie)
            return { horse ? HorseGait(in.m_Flat) : BikeGait(in.m_Flat), "_Whistle" };
        if (!horse)
            return BikePose(in);
        if (in.m_Flat >= Still && in.m_Forward < -0.5f)
            return { "HorseBack", HoldTail(in.m_Hold) };
        return { HorseGait(in.m_Flat), in.m_Flat >= Still ? Side(in.m_Lean) : "", HoldTail(in.m_Hold) };
    }

    /* Paraglider : de clip volgt waar hij heen gaat t.o.v. zijn lijf (Player_ParashawlGlide.bas). */
    constexpr Pose GlidePose(const Input& in) {
        if (in.m_Lean != 0)
            return { in.m_Lean > 0 ? "GlideL" : "GlideR" };
        if (in.m_Flat < 1.5f)
            return { "GlideN" };
        if (Abs(in.m_Left) > 0.8f)
            return { in.m_Left > 0.0f ? "GlideL" : "GlideR" };
        return { in.m_Forward < -0.5f ? "GlideB" : "Glide" };
    }

    /* Zwemmen : langzaam of snel, met bochten ; met een doel ook achteruit en opzij (Player_SwimMove.bas en SwimAtnMove.bas). */
    constexpr float SwimFastMin = 1.4f; /* m/s, schatting : het spel kiest op de stick */
    constexpr Pose SwimPose(const Input& in) {
        if (in.m_Lean == 0 && in.m_Flat > 0.4f) {
            if (Abs(in.m_Left) > 0.8f)
                return { in.m_Left > 0.0f ? "SwimSideL" : "SwimSideR" };
            if (in.m_Forward < -0.5f)
                return { "SwimBack" };
        }
        return { in.m_Flat < SwimFastMin ? "Swim" : "SwimFast", Side(in.m_Lean) };
    }

    constexpr float SealFastMin = 13.0f; /* zandrob op topsnelheid ; schatting */

    /* Wand : recht, opzij of schuin. side en vy in m/s. */
    constexpr const char* ClimbWay(float side, float vy) {
        if (Abs(side) < 0.15f || Abs(side) < 0.5f * Abs(vy))
            return vy < -0.1f ? "D" : "";
        if (Abs(side) > 2.0f * Abs(vy))
            return side > 0.0f ? "L" : "R";
        return vy > 0.0f ? (side > 0.0f ? "UL" : "UR") : (side > 0.0f ? "DL" : "DR");
    }

    /* Rechtop lopen : op een helling eigen clips. */
    constexpr const char* Uphill(int slope) { return slope > 0 ? "U" : slope < 0 ? "D" : ""; }

    constexpr Pose Choose(const Input& in) {
        const std::uint8_t s = in.m_State;
        if (Riding(s))
            return RidePose(in);
        if (s == ZoraRide && (in.m_Shot || in.m_Drawing || in.m_Hold == HoldRideAim)) { /* zit zoals op een paard */
            Input rides = in;
            rides.m_State = Horse;
            return RidePose(rides);
        }
        if (s == Glide)
            return GlidePose(in);
        if (s == Swim)
            return SwimPose(in);
        if (s == SandSeal)
            return { in.m_Flat >= SealFastMin ? "SealFast" : "Seal", Side(in.m_Lean) };
        if (s == Surf || s == SurfAir) {
            const bool air = s == SurfAir || in.m_Hold == HoldAirAim, aim = in.m_Hold == HoldSurfAim || in.m_Hold == HoldAirAim || in.m_Drawing;
            if (in.m_Shot || aim)
                return Pitched({ air ? "SurfAir" : "Surf", in.m_Shot ? "_Shot" : "_Aim" }, in, true);
            return { air ? "SurfAir" : in.m_Lean > 0 ? "SurfL" : in.m_Lean < 0 ? "SurfR" : in.m_Flat < 1.5f ? "SurfN" : "Surf" };
        }
        /* Boog : ook als hij tussen twee berichten al gespannen en geschoten heeft. */
        if (s == SneakAim || (s == Sneak && (in.m_Shot || in.m_Drawing))) {
            if (in.m_Pitch != 0)
                return Pitched({ in.m_Shot ? "SneakShot" : in.m_Flat >= 0.3f ? "SneakAimWalk" : "SneakAim" }, in, in.m_Shot || in.m_Flat < 0.3f);
            return { in.m_Shot ? "SneakShot" : in.m_Flat >= 0.3f ? "SneakAimWalk" : in.m_Lean > 0 ? "SneakTurnL" : in.m_Lean < 0 ? "SneakTurnR" : "SneakAim" };
        }
        if (s == Aim || ((in.m_Shot || in.m_Drawing) && (s == Ground || s == Guard || s == Lock || s == Fall))) {
            if (in.m_Hold == HoldAirAim || s == Fall || in.m_Vy < -2.0f)
                return Pitched({ in.m_Shot ? "ShotAir" : "AimAir" }, in, true);
            if (in.m_Pitch != 0) /* ook tijdens het pakken van een pijl : anders zakt hij na elk schot even terug */
                return Pitched({ in.m_Shot ? "Shot" : "Aim", AimedLegs(in) }, in, in.m_Flat < Still);
            if (!in.m_Shot && !in.m_Loading)
                return { "Aim", TurningLegs(in) };
            return { in.m_Shot ? "Shot" : "Load", AimedLegs(in) };
        }
        if (s == Slide && in.m_Flat >= Still && in.m_Forward < -0.5f)
            return { "SlideB" };
        if (s == Fall && in.m_Hold == HoldRoll)
            return { "Rolling" };
        if (s == Fall || (in.m_Vy < -4.0f && *CarryTail(s) != '\0'))
            return { "Fall", AirTail(in) };
        if (s == Frozen && in.m_Low)
            return { "SneakFrozen" };
        if (const char* fixed = FixedSequence(s))
            return { fixed };
        switch (s) {
            case Climb:
                return { "Climb", ClimbWay(in.m_Left * in.m_Flat, in.m_Vy) };
            case MoveUnsteady: return { "Unsteady", PlainLegs(in.m_Flat) };
            case Guard: return { "Guard", TurningLegs(in) };
            case RuneReady: return { "Rune", TurningLegs(in) };
            case RuneMagnesis:
                if (in.m_Rise != 0)
                    return { "Magnesis", in.m_Rise > 0 ? "U" : "D", AimedLegs(in, false) };
                return { "Magnesis", AimedLegs(in) };
            case Lock: return { "Lock", HoldTail(in.m_Hold), TurningLegs(in) };
            case Cooking:
                if (in.m_Flat < Still)
                    return { "Cook" };
                break; /* loopt nog naar de pan */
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
            case Sneak:
                if (in.m_Lean == 0 && in.m_Flat >= 0.3f && (in.m_Forward < -0.5f || Abs(in.m_Left) > 0.8f)) /* kijkt naar zijn doel */
                    return { in.m_Forward < -0.5f ? "SneakBack" : in.m_Left > 0.0f ? "SneakSideL" : "SneakSideR", HeldTail(in, false) };
                return { in.m_Flat < 0.3f ? "SneakWait" : in.m_Flat < SneakWalkMax ? "Sneak" : "SneakRun", HeldTail(in) };
            default: break;
        }
        if (in.m_Vy < -6.0f)
            return { "Fall", AirTail(in) };
        if (in.m_Flat < Still)
            return { "Wait", HeldTail(in) };
        if (in.m_Slope == 0 && in.m_Curve != 0 && in.m_Flat >= WalkMax && !BigTorch(in))
            return { in.m_Flat < RunMax ? "Run" : "Dash", Side(in.m_Curve), HeldTail(in) };
        return { in.m_Flat < WalkMax ? "Walk" : in.m_Flat < RunMax ? "Run" : "Dash", BigTorch(in) ? "" : Uphill(in.m_Slope), HeldTail(in) };
    }

    /* Houding met een begin (gaan zitten) die op zijn laatste beeld blijft staan : niet opnieuw starten. */
    constexpr bool OneWay(const char* s) { return Same(s, "Sit") || Same(s, "Cook"); }

    /* Rent hij in deze reeks (Run, RunL_S, DashU...) ? Niet Rune of RunEnd. */
    constexpr bool Runs(const char* s) {
        const char* const rest = s[0] == 'R' && s[1] == 'u' && s[2] == 'n' ? s + 3 : s[0] == 'D' && s[1] == 'a' && s[2] == 's' && s[3] == 'h' ? s + 4 : nullptr;
        if (rest == nullptr)
            return false;
        const char* const tail = *rest == 'L' || *rest == 'R' || *rest == 'U' || *rest == 'D' ? rest + 1 : rest;
        return *tail == '\0' || *tail == '_';
    }
    /* "" of "_S" achter base ; nullptr : een andere reeks. */
    constexpr const char* TailAfter(const char* s, const char* base) {
        while (*base != '\0' && *s == *base)
            s++, base++;
        return *base == '\0' && (*s == '\0' || *s == '_') ? s : nullptr;
    }
    /*
     * Korte clip tussen twee houdingen (Player_Wait.bas en Player_SquatWait.bas) : uitlopen, rechtop komen, hurken. ran : hij rende net
     * nog (tussendoor een beeld "Walk" telt niet). left : zijn linkervoet staat voor. Leeg : geen, de houding zelf begint meteen.
     */
    constexpr std::uint64_t BetweenMs = 400;
    constexpr Pose Between(const char* from, const char* to, bool ran, bool left) {
        const bool up = TailAfter(to, "Wait") != nullptr;
        const char* tail = up ? TailAfter(to, "Wait") : TailAfter(to, "SneakWait");
        if (tail == nullptr)
            return {};
        if (tail[0] != '\0' && tail[1] == 'F' && tail[2] != '\0')
            tail = tail[2] == 'L' ? "_L" : "_P"; /* brandend tweehandig wapen of speer */
        if (up && ran && (Runs(from) || TailAfter(from, "Walk") != nullptr))
            return { "RunEnd", left ? "L" : "R", tail };
        if (up && TailAfter(from, "SneakWait") != nullptr)
            return { "SneakUp", tail };
        if (!up && TailAfter(from, "Wait") != nullptr)
            return { "SneakDown", tail };
        return {};
    }

    /* Slag in het zadel : hele lijf (Player_CutHorseRide.bas), links of rechts, en hoe hoog. */
    enum class CutWay : std::uint8_t { Straight, Down2, Down1, Up1, Up2, BackUp, BackDown }; /* Down2 .. BackDown reizen als ActRideAim + 0 .. 5 */
    constexpr Pose RideCut(bool horse, bool left, std::uint8_t melee, CutWay way = CutWay::Straight) {
        constexpr const char* Right[] = { "Cut", "CutD2", "CutD1", "CutU1", "CutU2", "CutBU", "CutBD" };
        constexpr const char* Left[] = { "CutLeft", "CutLeftD2", "CutLeftD1", "CutLeftU1", "CutLeftU2", "CutLeftBU", "CutLeftBD" };
        const bool spear = melee == HoldSpear;
        if (spear && (way == CutWay::Down2 || way == CutWay::Up2))
            way = way == CutWay::Up2 ? CutWay::Up1 : CutWay::Down1;
        else if (!spear && way >= CutWay::BackUp)
            way = way == CutWay::BackUp ? CutWay::Up1 : CutWay::Down1;
        return { horse ? "Horse" : "Bike", (left ? Left : Right)[static_cast<int>(way)], MeleeTail(melee) };
    }
    /*
     * Aan welke kant slaat Link in het zadel ? De reeks heet links en rechts hetzelfde ; zijn hand (Weapon_R) niet : in de clips is die op
     * beeld 2 en 3 links van zijn midden (x 0,23 tot 0,96) of rechts (x -0,39 en verder). In rust houdt hij hem ook rechts, dus rechts
     * telt pas een beeld later. 1 links, -1 rechts, 0 nog niet te zien. age : beelden sinds het begin.
     */
    constexpr int RideCutSide(float x, std::uint32_t age) {
        return age < 2 ? 0 : x > 0.1f ? 1 : (x < -0.2f && age >= 3) || age >= 5 ? -1 : 0;
    }

    /*
     * Hoe hoog slaat hij, en bij de speer : schuin naar achteren ? Ook dat zegt zijn hand, op hetzelfde beeld (y omhoog en z voor, gemeten
     * in de 72 clips *_Attack_Horse_* en *_Attack_Motorcycle_*). Te paard zit hij 0,17 m lager. De grenzen liggen midden tussen twee clips.
     */
    constexpr CutWay RideCutWay(bool horse, bool left, std::uint8_t melee, float y, float z) {
        const float up = horse ? y + 0.17f : y;
        if (melee == HoldSpear) {
            if (left ? z < 0.4f : z < 0.0f)
                return up > (left ? 0.77f : 0.4f) ? CutWay::BackUp : CutWay::BackDown;
            if (left)
                return up > 0.4f ? CutWay::Up1 : CutWay::Down1; /* links heeft de speer geen rechte steek */
            return up > 0.53f ? CutWay::Up1 : up < 0.12f ? CutWay::Down1 : CutWay::Straight;
        }
        const bool wide = left && melee != HoldLsword; /* zwaard naar links : de hand gaat verder omhoog en omlaag */
        const float d = up - (melee == HoldLsword ? 0.5f : 0.38f), one = wide ? 0.17f : 0.105f, two = wide ? 0.47f : 0.31f;
        return d > two ? CutWay::Up2 : d > one ? CutWay::Up1 : d < -two ? CutWay::Down2 : d < -one ? CutWay::Down1 : CutWay::Straight;
    }

    /* Flurry rush : elke volgende slag heeft een eigen clip (Player_CutJustRush.bas) : zwaard 5, speer 7, tweehandig 2. nr vanaf 1. */
    constexpr Pose RushPose(int nr, std::uint8_t melee) {
        constexpr const char* Numbers[] = { "", "2", "3", "4", "5", "6", "7" };
        const int cuts = melee == HoldLsword ? 2 : melee == HoldSpear ? 7 : 5;
        return { "CutRush", Numbers[(nr < 1 ? 0 : nr - 1) % cuts], melee == HoldLsword ? "_L" : melee == HoldSpear ? "_P" : "" };
    }

    /* Slagen met een eigen vorm per wapen ; de rest heeft alleen die van het zwaard. */
    struct CutVariant { const char* m_Name; bool m_Lsword; };
    constexpr CutVariant WeaponCuts[] = {
        { "CutS1", true }, { "CutS2", false }, { "CutS3", false }, { "CutSF", true }, { "CutDash", true }, { "CutFall", true },
        { "CutJump", true }, { "CutLand", true }, { "CutFallLand", true }, { "CutCharge", true }, { "CutRush", true },
        { "CutNinja", true }, { "CutJust", true }, { "CutJustEnd", true },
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
        for (const char* part : { p.m_Base, p.m_Mid, p.m_Tail, p.m_End })
            for (; part != nullptr && *part != '\0'; part++) {
                if (n + 1 >= size)
                    return false;
                out[n++] = *part;
            }
        out[n] = '\0';
        return n != 0;
    }

}
