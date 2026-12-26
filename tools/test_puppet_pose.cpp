/* Keuze van de reeks van de pop (puppet_pose.hpp), alleen static_assert : compileren is de test. */
#include "../plugin/overlay/source/program/puppet_look.hpp"
#include "../plugin/overlay/source/program/puppet_pose.hpp"

#include <string_view>

using namespace coop::puppet_pose;

namespace {

    struct Name { char m_Text[24] = {}; };
    constexpr Name Of(const Input& in) {
        Name n;
        Join(n.m_Text, sizeof(n.m_Text), Choose(in));
        return n;
    }
    constexpr bool Is(const Input& in, std::string_view want) { return std::string_view(Of(in).m_Text) == want; }

    constexpr Input At(std::uint8_t state, float flat, std::uint8_t hold = HoldNone) {
        Input in;
        in.m_State = state;
        in.m_Hold = hold;
        in.m_Melee = hold >= HoldSword && hold <= HoldSpear ? hold : static_cast<std::uint8_t>(HoldNone);
        in.m_Flat = flat;
        in.m_Forward = 1.0f;
        return in;
    }
    constexpr Input Going(Input in, float forward, float left) { in.m_Forward = forward; in.m_Left = left; return in; }
    constexpr Input Shot(Input in) { in.m_Shot = in.m_Drawing = true; return in; }
    constexpr Input Vy(Input in, float vy) { in.m_Vy = vy; return in; }
    constexpr Input Burning(Input in) { in.m_Burning = true; return in; }

    /* Brandende fakkel omhoog : staan, lopen, rennen, helling, sluipen. Niet bij de boog, een speer, vallen of klimmen. */
    static_assert(Is(Burning(At(Ground, 0.0f, HoldSword)), "Wait_F") && Is(Burning(At(Ground, 2.0f, HoldSword)), "Walk_F")
        && Is(Burning(At(Ground, 5.0f, HoldSword)), "Run_F") && Is(Burning(At(Ground, 9.0f, HoldSword)), "Dash_F"));
    static_assert(Is(Burning(At(Sneak, 1.0f, HoldSword)), "Sneak_F") && Is(Burning(Going(At(Sneak, 1.0f, HoldSword), -1.0f, 0.1f)), "SneakBack_F"));
    static_assert(Is(Burning(At(Ground, 0.0f, HoldBow)), "Wait_B") && Is(Burning(At(Ground, 0.0f, HoldSpear)), "Wait_FP") && Is(Burning(At(Ground, 0.0f)), "Wait")
        && Is(Burning(Vy(At(Ground, 5.0f, HoldSword), -8.0f)), "Fall_F") && Is(Burning(At(Climb, 0.0f, HoldSword)), "Climb"));

    /* Bochten : rennen pas bij een echte bocht, een paard eerder ; een helling gaat voor. Rollen en de snelle zandrob. */
    constexpr Input Curving(Input in, float turn) { in.m_Curve = Curve(0, turn); in.m_Lean = Lean(0, turn); return in; }
    constexpr Input Uphill(Input in) { in.m_Slope = 1; return in; }
    static_assert(Is(Curving(At(Ground, 5.0f), 0.8f), "Run") && Is(Curving(At(Ground, 5.0f, HoldSword), 1.5f), "RunL_S")
        && Is(Curving(At(Ground, 9.0f), -1.5f), "DashR") && Is(Curving(At(Ground, 2.0f), 1.5f), "Walk") && Is(Uphill(Curving(At(Ground, 5.0f), 1.5f)), "RunU")
        && Is(Burning(Curving(At(Ground, 5.0f, HoldSword), 1.5f)), "RunL_F"));
    static_assert(Is(Curving(At(Horse, 5.0f), 0.6f), "HorseG2L") && Is(Curving(At(Horse, 15.0f), -0.6f), "HorseTopR") && Is(Curving(At(Horse, 0.0f), 0.6f), "HorseWait")
        && Is(Curving(At(Horse, 5.0f, HoldRideAim), 0.6f), "HorseAim0"));
    static_assert(Is(At(Fall, 5.0f, HoldRoll), "Rolling") && Is(At(Fall, 5.0f), "Fall") && Is(At(SandSeal, 8.0f), "Seal")
        && Is(Curving(At(SandSeal, 15.0f), 0.6f), "SealFastL"));

    /* Gezicht, stof en stem bij de reeks van zijn lijf (puppet_look.hpp). */
    constexpr bool Eq(const char* a, std::string_view b) { return a != nullptr && std::string_view(a) == b; }
    namespace look = coop::puppet_look;
    static_assert(look::SplashFor(0.0f) == nullptr && look::SplashFor(-0.05f) == nullptr && look::SplashFor(-0.1f) != nullptr
        && look::SplashFor(-0.4f) != nullptr && !Eq(look::SplashFor(-0.1f), look::SplashFor(-0.4f)));
    static_assert(Eq(look::FaceFor("Wait_S"), "FaceNormal") && Eq(look::FaceFor("DamageS_B"), "FacePain") && Eq(look::FaceFor("Dead"), "FaceDead")
        && Eq(look::FaceFor("Get"), "FaceGet") && Eq(look::FaceFor("GetUp_F"), "FacePain") && Eq(look::FaceFor("HorseTop"), "FaceSerious")
        && Eq(look::FaceFor("HorseAim0"), "FaceBattle") && Eq(look::FaceFor("BikeCutLeft_S"), "FaceBattle") && Eq(look::FaceFor("BikeMove_S"), "FaceNormal") && Eq(look::FaceFor("Lock_SWF"), "FaceBattle")
        && Eq(look::FaceFor("LookAround"), "FaceLook") && Eq(look::FaceFor("Load"), "FaceBattle"));
    static_assert(look::Once("FacePain") && !look::Once("FaceCold") && Eq(look::SkinFor(Frozen), "SkinCold") && Eq(look::SkinFor(Ground), "SkinNormal"));
    static_assert(Eq(look::Find(look::Puffs, "StepL"), "SideStep") && look::Find(look::Puffs, "StepEdL") == nullptr && look::Find(look::Puffs, "Wait") == nullptr
        && Eq(look::Find(look::Puffs, "LandHard"), "FallLandDamage") && Eq(look::Find(look::Puffs, "Land"), "FallLand"));
    static_assert(Eq(look::TrailFor("Surf"), "ShieldSurf") && look::TrailFor("SurfAir") == nullptr && look::TrailFor("SurfN") == nullptr
        && look::TrailFor("SurfLand") == nullptr && look::TrailFor("GlideOn") == nullptr && Eq(look::TrailFor("GlideL"), "ParashawlGlide"));

    /* Gewoon lopen, met en zonder wapen. */
    static_assert(Is(At(Ground, 0.0f), "Wait") && Is(At(Ground, 2.0f), "Walk") && Is(At(Ground, 5.0f), "Run") && Is(At(Ground, 8.0f), "Dash"));
    static_assert(Is(At(Ground, 5.0f, HoldSword), "Run_S") && Is(At(Ground, 0.0f, HoldBow), "Wait_B") && Is(At(Sneak, 1.0f, HoldSpear), "Sneak_P"));
    static_assert(Is(Vy(At(Ground, 5.0f, HoldSword), -8.0f), "Fall_S") && Is(At(Fall, 1.0f, HoldBow), "Fall_B") && Is(Burning(At(Fall, 1.0f, HoldSpear)), "Fall_FP"));
    /* Boog gespannen : de benen lopen vooruit, achteruit en opzij door. */
    static_assert(Is(At(Aim, 0.0f, HoldBow), "Aim") && Is(At(Aim, 2.0f, HoldBow), "AimWF") && Is(Going(At(Aim, 4.0f), -1.0f, 0.1f), "AimRB"));
    static_assert(Is(Going(At(Aim, 2.0f), 0.1f, 1.0f), "AimWL") && Is(Going(At(Aim, 2.0f), 0.1f, -1.0f), "AimWR"));
    static_assert(Is(Shot(At(Aim, 2.0f)), "ShotWF") && Is(Shot(At(Ground, 0.0f)), "Shot") && Is(Shot(At(Sneak, 0.0f)), "SneakShot"));
    static_assert(Is(At(Aim, 2.0f, HoldAirAim), "AimAir") && Is(Shot(At(Aim, 2.0f, HoldAirAim)), "ShotAir") && Is(At(SneakAim, 1.0f), "SneakAimWalk"));
    /* Rijden : wapen in de hand, richten naar twaalf kanten, slaan links en rechts, gooien. */
    constexpr Input Aimed(Input in, int aim) { in.m_Aim = aim; return in; }
    /* Boog omhoog en omlaag : grenzen, en bij elke stand de goede reeks. */
    constexpr Input Pitch(Input in, int pitch) { in.m_Pitch = pitch; return in; }
    static_assert(BowPitch(0, 7.0f) == 0 && BowPitch(0, 20.0f) == 0 && BowPitch(0, 22.0f) == 1 && BowPitch(1, 17.0f) == 1 && BowPitch(1, 15.0f) == 0
        && BowPitch(0, 45.0f) == 2 && BowPitch(2, 40.0f) == 2 && BowPitch(2, 37.0f) == 1 && BowPitch(1, 42.0f) == 1 && BowPitch(0, -8.0f) == -1
        && BowPitch(0, -30.0f) == -2 && BowPitch(-2, -26.0f) == -2 && BowPitch(2, -30.0f) == -2 && BowPitch(1, -3.0f) == 0 && BowPitch(-1, -3.0f) == -1);
    static_assert(Is(Pitch(At(Aim, 0.0f, HoldBow), 1), "Aim_U1") && Is(Pitch(At(Aim, 0.0f), -2), "Aim_D2") && Is(Pitch(At(Aim, 2.0f), 2), "AimWF_U")
        && Is(Pitch(Shot(At(Aim, 0.0f)), 2), "Shot_U2") && Is(Pitch(Shot(At(Aim, 4.0f)), -1), "ShotRF_D") && Is(Pitch(At(Ground, 0.0f), 2), "Wait"));
    static_assert(Is(Pitch(At(SneakAim, 0.0f), 1), "SneakAim_U1") && Is(Pitch(At(SneakAim, 1.0f), -2), "SneakAimWalk_D") && Is(Pitch(Shot(At(SneakAim, 1.0f)), -2), "SneakShot_D2")
        && Is(Pitch(At(Aim, 2.0f, HoldAirAim), -2), "AimAir_D2") && Is(Pitch(Shot(At(Aim, 2.0f, HoldAirAim)), 1), "ShotAir_U1"));
    static_assert(Is(Pitch(At(Surf, 9.0f, HoldSurfAim), 1), "Surf_Aim_U1") && Is(Pitch(Shot(At(Surf, 9.0f, HoldAirAim)), -1), "SurfAir_Shot_D1"));
    static_assert(Is(Pitch(Aimed(At(Horse, 5.0f, HoldRideAim), 11), 1), "HorseAim11_U") && Is(Pitch(Shot(Aimed(At(Bike, 5.0f, HoldRideAim), 3)), -2), "BikeAim3_D"));
    static_assert(Is(At(ZoraRide, 5.0f), "ZoraRide") && Is(Aimed(At(ZoraRide, 5.0f, HoldRideAim), 2), "HorseAim2") && Is(Pitch(Shot(At(ZoraRide, 5.0f)), 1), "HorseAim0_U"));
    static_assert(Is(At(Horse, 5.0f, HoldRideAim), "HorseAim0") && Is(Shot(At(Horse, 5.0f, HoldRideAim)), "HorseShot0")
        && Is(Aimed(At(Bike, 5.0f, HoldRideAim), 11), "BikeAim11") && Is(Shot(Aimed(At(Wheelie, 5.0f), 3)), "BikeShot3") && Is(Aimed(At(Bike, 5.0f, HoldRideAim), 12), "BikeAim0"));
    static_assert(Is(At(Bike, 5.0f, HoldSword), "BikeMove_S") && Is(At(Wheelie, 9.0f, HoldBow), "BikeWheelie_B") && Is(At(Horse, 0.0f, HoldSpear), "HorseWait_P")
        && Is(At(Bike, 5.0f, HoldRideThrow), "BikeThrow_S") && Is(At(Horse, 5.0f, HoldRideThrow), "HorseThrow_S"));
    static_assert(AimSector(0, -18.0f) == 0 && AimSector(0, 72.0f) == 3 && AimSector(0, 162.0f) == 6 && AimSector(0, -168.0f) == 7 && AimSector(0, -108.0f) == 9
        && AimSector(0, -48.0f) == 11 && AimSector(0, 0.0f) == 0 && AimSector(1, 0.0f) == 1 && AimSector(11, -30.0f) == 11 && AimSector(0, 4.0f) == 1);
    static_assert(!BowDrawnAt(0.1f, 0.4f, -0.2f) && BowDrawnAt(-0.25f, 0.62f, 0.75f));
    static_assert(RideCutSide(0.5f, 1) == 0 && RideCutSide(0.5f, 2) == 1 && RideCutSide(-0.36f, 2) == 0 && RideCutSide(-0.6f, 3) == -1
        && RideCutSide(0.0f, 4) == 0 && RideCutSide(0.0f, 5) == -1);
    static_assert(Is(At(Bike, 20.0f), "BikeTop") && Is(At(Bike, 5.0f, HoldRideWhistle), "BikeMove_Whistle") && Is(At(Horse, 5.0f, HoldSword), "HorseG2_S"));
    static_assert(Is(Going(At(Horse, 1.5f), -1.0f, 0.1f), "HorseBack") && Is(Going(At(Horse, 1.5f, HoldSword), -1.0f, 0.1f), "HorseBack_S"));
    static_assert(Is(At(Sneak, 1.0f), "Sneak") && Is(At(Sneak, 2.5f, HoldSword), "SneakRun_S"));
    /* Geraakt : een staande wankel alleen als hij op zijn voeten staat. */
    static_assert(OffFeet(Climb) && OffFeet(SwimWait) && OffFeet(Glide) && OffFeet(LadderUp) && OffFeet(Waterfall));
    static_assert(!OffFeet(Ground) && !OffFeet(Guard) && !OffFeet(Horse) && !OffFeet(Sneak) && !OffFeet(Carry) && !OffFeet(Lock));
    /* Fluiten : staand, lopend, en rennend met B (whistle sprint). */
    static_assert(Is(At(Whistle, 0.0f), "Whistle") && Is(At(Whistle, 2.0f), "WhistleWalk") && Is(At(Whistle, 5.0f), "WhistleRun")
        && Is(At(Whistle, 8.0f), "WhistleDash") && Is(At(SneakWhistle, 0.0f), "SneakWhistle"));
    /* Doel vasthouden, schild, opladen, gooien, dragen, klimmen. */
    static_assert(Is(Going(At(Lock, 2.0f, HoldSpear), 0.0f, 1.0f), "Lock_PWL") && Is(At(Lock, 0.0f), "Lock") && Is(At(Guard, 4.0f), "GuardRF"));
    static_assert(Is(At(Charging, 5.0f, HoldLsword), "Charge_LWF") && Is(At(Charging, 0.0f), "Charge_S") && Is(At(ThrowAim, 5.0f, HoldSpear), "Throw_PRun"));
    static_assert(Is(At(CarryBarrel, 2.0f), "CarryBarrelWalk") && Is(At(Carry, 0.0f), "Carry"));
    static_assert(Is(Vy(Going(At(Climb, 0.1f), 1.0f, 0.0f), 0.8f), "Climb") && Is(Vy(At(Climb, 0.0f), -0.8f), "ClimbD")
        && Is(Vy(Going(At(Climb, 0.8f), 0.0f, 1.0f), 0.1f), "ClimbL"));

    /* V1.1 : bochten, paraglider, schildsurfen, hellingen, opladen in het zadel, nieuwe pijl. */
    constexpr Input Turning(Input in, int lean) { in.m_Lean = lean; return in; }
    constexpr Input Sloped(Input in, int slope) { in.m_Slope = slope; return in; }
    constexpr Input Loading(Input in) { in.m_Loading = true; return in; }
    static_assert(Is(Turning(At(Bike, 5.0f), 1), "BikeMoveL") && Is(Turning(At(Bike, 25.0f), -1), "BikeTopR") && Is(Turning(At(Bike, 0.2f), 1), "BikeTurnL"));
    static_assert(Is(Turning(At(Bike, 9.0f, HoldRideDrift), -1), "BikeDriftR") && Is(At(Bike, 9.0f, HoldRideDrift), "BikeDriftL")
        && Is(At(Bike, 5.0f, HoldRideSlide), "BikeSlide") && Is(At(Bike, 0.0f, HoldRideBoost), "BikeBoost") && Is(At(Bike, 5.0f, HoldRideBoost), "BikeMove"));
    static_assert(Is(Turning(At(Wheelie, 9.0f), 1), "BikeWheelieL") && Is(Turning(At(Bike, 5.0f, HoldSword), 1), "BikeMoveL_S"));
    static_assert(Is(At(Horse, 5.0f, HoldRideCharge), "HorseCharge_S") && Is(At(Bike, 5.0f, HoldRideCharge), "BikeCharge_S"));
    static_assert(Is(At(Glide, 5.0f), "Glide") && Is(At(Glide, 0.5f), "GlideN") && Is(Going(At(Glide, 4.0f), -1.0f, 0.1f), "GlideB")
        && Is(Going(At(Glide, 4.0f), 0.1f, -1.0f), "GlideR") && Is(Turning(At(Glide, 5.0f), 1), "GlideL"));
    static_assert(Is(At(Surf, 9.0f), "Surf") && Is(At(Surf, 0.2f), "SurfN") && Is(Turning(At(Surf, 9.0f), -1), "SurfR") && Is(At(SurfAir, 9.0f), "SurfAir"));
    static_assert(Is(At(Surf, 9.0f, HoldSurfAim), "Surf_Aim") && Is(Shot(At(Surf, 9.0f)), "Surf_Shot") && Is(At(Surf, 9.0f, HoldAirAim), "SurfAir_Aim"));
    static_assert(Is(Burning(Sloped(At(Ground, 5.0f, HoldSword), 1)), "RunU_F"));
    static_assert(Is(Sloped(At(Ground, 2.0f), 1), "WalkU") && Is(Sloped(At(Ground, 5.0f, HoldSpear), -1), "RunD_P") && Is(Sloped(At(Ground, 0.0f), 1), "Wait"));
    static_assert(Is(Loading(At(Aim, 2.0f, HoldBow)), "LoadWF") && Is(Loading(At(Aim, 0.0f)), "Load"));
    static_assert(Is(Vy(Going(At(Climb, 0.8f), 0.0f, 1.0f), 0.8f), "ClimbUL") && Is(Vy(Going(At(Climb, 0.8f), 0.0f, -1.0f), -0.8f), "ClimbDR"));
    static_assert(Is(At(Swim, 1.0f), "Swim") && Is(At(Swim, 2.0f), "SwimFast") && Is(Turning(At(Swim, 2.0f), 1), "SwimFastL")
        && Is(Going(At(Swim, 1.0f), -1.0f, 0.0f), "SwimBack") && Is(Going(At(Swim, 1.0f), 0.0f, 1.0f), "SwimSideL"));
    static_assert(Is(Going(At(Sneak, 1.0f, HoldSword), 0.0f, -1.0f), "SneakSideR_S") && Is(Going(At(Slide, 5.0f), -1.0f, 0.0f), "SlideB") && Is(At(Slide, 5.0f), "Slide"));
    static_assert(Is(At(MoveUnsteady, 2.0f), "UnsteadyWalk") && Is(At(TreeTop, 0.0f), "TreeTop") && Is(Turning(At(SandSeal, 9.0f), -1), "SealR"));
    static_assert(Same(RushPose(1, HoldSword).m_Mid, "") && Same(RushPose(2, HoldSword).m_Mid, "2") && Same(RushPose(6, HoldSword).m_Mid, "")
        && Same(RushPose(3, HoldLsword).m_Mid, "") && Same(RushPose(7, HoldSpear).m_Mid, "7") && Same(RushPose(7, HoldSpear).m_Tail, "_P"));
    static_assert(Lean(0, 0.3f) == 0 && Lean(1, 0.3f) == 1 && Lean(0, 0.5f) == 1 && Lean(1, -0.5f) == -1 && Lean(-1, 0.3f) == 0);
    static_assert(Slope(0, 4.0f, 1.0f) == 0 && Slope(0, 4.0f, 2.4f) == 1 && Slope(1, 4.0f, 1.4f) == 1 && Slope(0, 4.0f, -2.4f) == -1
        && Slope(0, 0.3f, 1.0f) == 0 && Slope(0, 3.0f, 6.0f) == 0);

    /* Deel 4 : zitten, koken, op de plek draaien, Magnesis omhoog, brandend tweehandig wapen, korte clips tussen twee houdingen. */
    constexpr Input Rising(Input in, int rise) { in.m_Rise = rise; return in; }
    static_assert(Is(At(SitFire, 0.0f), "Sit") && Is(At(Cooking, 0.0f), "Cook") && Is(At(Cooking, 2.0f), "Walk") && OneWay("Sit") && !OneWay("SitEnd"));
    static_assert(Is(Turning(At(Lock, 0.0f, HoldSword), 1), "Lock_STL") && Is(Turning(At(Aim, 0.0f), -1), "AimTR") && Is(Turning(At(Guard, 2.0f), 1), "GuardWF")
        && Is(Shot(Turning(At(Aim, 0.0f), 1)), "Shot") && Is(Turning(At(SneakAim, 0.0f), 1), "SneakTurnL") && Is(Turning(At(RuneReady, 0.0f), 1), "RuneTL"));
    static_assert(Is(Rising(At(RuneMagnesis, 0.0f), 1), "MagnesisU") && Is(Rising(At(RuneMagnesis, 4.0f), -1), "MagnesisDWF") && Is(At(RuneMagnesis, 4.0f), "MagnesisRF")
        && Rise(0, 0.3f) == 0 && Rise(1, 0.3f) == 1 && Rise(0, -0.5f) == -1);
    static_assert(Is(Burning(At(Ground, 5.0f, HoldLsword)), "Run_FL") && Is(Burning(Curving(At(Ground, 5.0f, HoldLsword), 1.5f)), "Run_FL")
        && Is(Burning(Sloped(At(Ground, 5.0f, HoldSpear), 1)), "Run_FP") && Is(Burning(Going(At(Sneak, 1.0f, HoldSpear), -1.0f, 0.1f)), "SneakBack_P"));
    constexpr bool Joins(const Pose& p, std::string_view want) {
        Name n;
        return Join(n.m_Text, sizeof(n.m_Text), p) ? std::string_view(n.m_Text) == want : want.empty();
    }
    static_assert(Runs("Run") && Runs("RunL_S") && Runs("DashU") && Runs("Dash_FL") && !Runs("Rune") && !Runs("RuneUse_S") && !Runs("RunEndL") && !Runs("Walk"));
    static_assert(Joins(Between("Run_S", "Wait_S", true, true), "RunEndL_S") && Joins(Between("DashR", "Wait", true, false), "RunEndR")
        && Joins(Between("Walk", "Wait", true, true), "RunEndL") && Joins(Between("Walk", "Wait", false, true), "") && Joins(Between("RunEndL", "Wait", true, true), ""));
    static_assert(Joins(Between("SneakWait_B", "Wait_B", false, true), "SneakUp_B") && Joins(Between("Wait", "SneakWait", false, true), "SneakDown")
        && Joins(Between("Sneak", "SneakWait", false, true), "") && Joins(Between("Run_FL", "Wait_FL", true, true), "RunEndL_L")
        && Joins(Between("Run_F", "Wait_F", true, true), "RunEndL_F") && Joins(Between("Run", "WaterfallJump", true, true), "") && Joins(Between("CutS1", "Wait", true, true), ""));

    /* V1.2, dag 2 : dragen in de lucht, bevroren, opladen op een scheve motor, hoogte van een slag in het zadel (hand uit de clips). */
    static_assert(Is(Vy(At(Carry, 3.0f), -8.0f), "Fall_HR") && Is(Vy(At(CarryPot, 3.0f), -8.0f), "Fall_HP") && Is(Vy(At(CarryItem, 1.0f), -5.0f), "CarryItemWalk")
        && Is(Vy(At(Carry, 3.0f), -1.0f), "CarryRun"));
    constexpr Input Low(Input in) { in.m_Low = true; return in; }
    static_assert(Is(At(Frozen, 0.0f), "Frozen") && Is(Low(At(Frozen, 0.0f)), "SneakFrozen") && Is(Low(At(Sneak, 0.0f)), "SneakWait"));
    static_assert(Is(Turning(At(Bike, 5.0f, HoldRideCharge), 1), "BikeChargeL_S") && Is(Turning(At(Horse, 5.0f, HoldRideCharge), 1), "HorseCharge_S"));
    static_assert(RideCutWay(false, true, HoldSword, 1.01f, 0.46f) == CutWay::Up2 && RideCutWay(false, true, HoldSword, 0.72f, 0.44f) == CutWay::Up1
        && RideCutWay(false, true, HoldSword, 0.37f, 0.44f) == CutWay::Straight && RideCutWay(false, true, HoldSword, 0.03f, 0.44f) == CutWay::Down1
        && RideCutWay(false, true, HoldSword, -0.21f, 0.44f) == CutWay::Down2 && RideCutWay(true, true, HoldSword, 0.80f, 0.35f) == CutWay::Up2
        && RideCutWay(true, true, HoldSword, 0.21f, 0.38f) == CutWay::Straight && RideCutWay(true, true, HoldSword, -0.34f, 0.38f) == CutWay::Down2);
    static_assert(RideCutWay(false, false, HoldSword, 0.75f, 0.72f) == CutWay::Up2 && RideCutWay(false, false, HoldSword, 0.57f, 0.78f) == CutWay::Up1
        && RideCutWay(true, false, HoldSword, 0.17f, 0.78f) == CutWay::Straight && RideCutWay(true, false, HoldSword, 0.0f, 0.78f) == CutWay::Down1
        && RideCutWay(true, false, HoldSword, -0.13f, 0.78f) == CutWay::Down2);
    static_assert(RideCutWay(true, false, HoldLsword, 0.72f, 0.29f) == CutWay::Up2 && RideCutWay(true, false, HoldLsword, 0.51f, 0.34f) == CutWay::Up1
        && RideCutWay(false, false, HoldLsword, 0.51f, 0.33f) == CutWay::Straight && RideCutWay(true, false, HoldLsword, 0.17f, 0.34f) == CutWay::Down1
        && RideCutWay(false, true, HoldLsword, 0.04f, 0.43f) == CutWay::Down2);
    static_assert(RideCutWay(true, false, HoldSpear, 0.17f, 0.72f) == CutWay::Straight && RideCutWay(true, false, HoldSpear, 0.57f, 0.55f) == CutWay::Up1
        && RideCutWay(false, false, HoldSpear, -0.09f, 0.61f) == CutWay::Down1 && RideCutWay(false, false, HoldSpear, 0.72f, -0.64f) == CutWay::BackUp
        && RideCutWay(true, false, HoldSpear, -0.09f, -0.63f) == CutWay::BackDown && RideCutWay(false, true, HoldSpear, 0.58f, -0.04f) == CutWay::BackDown
        && RideCutWay(true, true, HoldSpear, 0.80f, -0.08f) == CutWay::BackUp && RideCutWay(true, true, HoldSpear, -0.29f, 0.90f) == CutWay::Down1
        && RideCutWay(false, true, HoldSpear, 0.93f, 0.79f) == CutWay::Up1);
    static_assert(Joins(RideCut(false, true, HoldSword, CutWay::Up2), "BikeCutLeftU2_S") && Joins(RideCut(true, false, HoldSpear, CutWay::BackDown), "HorseCutBD_P")
        && Joins(RideCut(true, false, HoldSpear, CutWay::Up2), "HorseCutU1_P") && Joins(RideCut(true, false, HoldLsword, CutWay::BackUp), "HorseCutU1_L")
        && Joins(RideCut(false, false, HoldLsword), "BikeCut_L"));

    /* Slagen per wapensoort. */
    static_assert(std::string_view(CutTail("CutS1", HoldLsword)) == "_L" && std::string_view(CutTail("CutS2", HoldLsword)).empty()
        && std::string_view(CutTail("CutS2", HoldSpear)) == "_P" && std::string_view(CutTail("Jump", HoldSpear)).empty());

    /* Op- en afstappen : heup uit de clips (beeld 12), voor een derde overgelopen vanuit staan ; ook gehurkt aangeslopen. */
    static_assert(RideOnCode(0.29f, -0.03f, false) == ActRideOnL && RideOnCode(-0.29f, -0.03f, false) == ActRideOnR);
    static_assert(RideOnCode(0.29f, 0.25f, false) == ActRideOnLF && RideOnCode(-0.29f, 0.25f, false) == ActRideOnRF);
    static_assert(RideOnCode(-0.05f, 0.50f, false) == ActRideOnF && RideOnCode(0.0f, -0.50f, false) == ActRideOnB);
    static_assert(RideOnCode(0.27f, -0.20f, false) == ActRideOnL && RideOnCode(0.0f, 0.09f, false) == 0 && RideOnCode(0.0f, -0.25f, false) == 0);
    static_assert(RideOnCode(-0.29f, 0.25f, true) == ActBikeOnR && RideOnCode(0.0f, -0.5f, true) == ActBikeOnB);
    static_assert(RideOffCode(0.10f, 0.0f, false) == ActRideOffL && RideOffCode(-0.10f, 2.07f, false) == ActRideOffR && RideOffCode(-0.10f, 0.1f, true) == ActBikeOffR);
    static_assert(RideOffCode(0.0f, 0.67f, false) == ActRideOffB && RideOffCode(0.0f, 2.74f, false) == ActRideOffB);
    static_assert(RideOffCode(0.01f, 0.08f, false) == 0 && RideOffCode(0.01f, 2.07f, false) == 0); /* galopperen */
    static_assert(StepsOn(ActBikeOnU) && !StepsOn(ActRideOffL) && StepsOff(ActBikeOffR) && !StepsOff(ActRideJump));

    /* Rij van acties : geen verlies bij twee tegelijk ; elke actie minstens twee beelden en 100 ms zichtbaar. */
    static_assert(FirstUnread(3, 5, 8) == 3 && FirstUnread(3, 30, 8) == 22 && FirstUnread(0xffffffffu, 1, 8) == 0xffffffffu);
    static_assert(!NextActionReady(ActBowShoot, 83, 1) && !NextActionReady(ActBowShoot, 66, 2) && NextActionReady(ActBowShoot, 166, 2));
    static_assert(NextActionReady(ActGuardHit, 0, 0) && Urgent(15));
    static_assert(static_cast<unsigned>(HoldCode) + HoldCount <= 255 && HoldsSlate(Scope) && HoldsSlate(PadLook) && !HoldsSlate(Lock) && !HoldsSlate(PadSet));

}

int main() { return 0; }
