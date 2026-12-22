/* Keuze van de reeks van de pop (puppet_pose.hpp), alleen static_assert : compileren is de test. */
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

    /* Gewoon lopen, met en zonder wapen. */
    static_assert(Is(At(Ground, 0.0f), "Wait") && Is(At(Ground, 2.0f), "Walk") && Is(At(Ground, 5.0f), "Run") && Is(At(Ground, 8.0f), "Dash"));
    static_assert(Is(At(Ground, 5.0f, HoldSword), "Run_S") && Is(At(Ground, 0.0f, HoldBow), "Wait_B") && Is(At(Sneak, 1.0f, HoldSpear), "Sneak_P"));
    static_assert(Is(Vy(At(Ground, 5.0f, HoldSword), -8.0f), "Fall"));
    /* Boog gespannen : de benen lopen vooruit, achteruit en opzij door. */
    static_assert(Is(At(Aim, 0.0f, HoldBow), "Aim") && Is(At(Aim, 2.0f, HoldBow), "AimWF") && Is(Going(At(Aim, 4.0f), -1.0f, 0.1f), "AimRB"));
    static_assert(Is(Going(At(Aim, 2.0f), 0.1f, 1.0f), "AimWL") && Is(Going(At(Aim, 2.0f), 0.1f, -1.0f), "AimWR"));
    static_assert(Is(Shot(At(Aim, 2.0f)), "ShotWF") && Is(Shot(At(Ground, 0.0f)), "Shot") && Is(Shot(At(Sneak, 0.0f)), "SneakShot"));
    static_assert(Is(At(Aim, 2.0f, HoldAirAim), "AimAir") && Is(Shot(At(Aim, 2.0f, HoldAirAim)), "ShotAir") && Is(At(SneakAim, 1.0f), "SneakAimWalk"));
    /* Rijden : alleen het bovenlijf verandert. */
    static_assert(Is(At(Horse, 5.0f, HoldRideAim), "HorseG2_Aim") && Is(Shot(At(Horse, 5.0f, HoldRideAim)), "HorseG2_Shot"));
    static_assert(Is(At(Bike, 20.0f), "BikeTop") && Is(At(Bike, 5.0f, HoldRideWhistle), "BikeMove_Whistle") && Is(At(Horse, 5.0f, HoldSword), "HorseG2"));
    /* Fluiten : staand, lopend, en rennend met B (whistle sprint). */
    static_assert(Is(At(Whistle, 0.0f), "Whistle") && Is(At(Whistle, 2.0f), "WhistleWalk") && Is(At(Whistle, 5.0f), "WhistleRun")
        && Is(At(Whistle, 8.0f), "WhistleDash") && Is(At(SneakWhistle, 0.0f), "SneakWhistle"));
    /* Doel vasthouden, schild, opladen, gooien, dragen, klimmen. */
    static_assert(Is(Going(At(Lock, 2.0f, HoldSpear), 0.0f, 1.0f), "Lock_PWL") && Is(At(Lock, 0.0f), "Lock") && Is(At(Guard, 4.0f), "GuardRF"));
    static_assert(Is(At(Charging, 5.0f, HoldLsword), "Charge_LWF") && Is(At(Charging, 0.0f), "Charge_S") && Is(At(ThrowAim, 5.0f, HoldSpear), "Throw_PRun"));
    static_assert(Is(At(CarryBarrel, 2.0f), "CarryBarrelWalk") && Is(At(Carry, 0.0f), "Carry"));
    static_assert(Is(Vy(Going(At(Climb, 0.1f), 1.0f, 0.0f), 0.8f), "Climb") && Is(Vy(At(Climb, 0.0f), -0.8f), "ClimbD")
        && Is(Vy(Going(At(Climb, 0.8f), 0.0f, 1.0f), 0.1f), "ClimbL"));

    /* Slagen per wapensoort. */
    static_assert(std::string_view(CutTail("CutS1", HoldLsword)) == "_L" && std::string_view(CutTail("CutS2", HoldLsword)).empty()
        && std::string_view(CutTail("CutS2", HoldSpear)) == "_P" && std::string_view(CutTail("Jump", HoldSpear)).empty());

    /* Rij van acties : geen verlies bij twee tegelijk ; elke actie minstens twee beelden en 100 ms zichtbaar. */
    static_assert(FirstUnread(3, 5, 8) == 3 && FirstUnread(3, 30, 8) == 22 && FirstUnread(0xffffffffu, 1, 8) == 0xffffffffu);
    static_assert(!NextActionReady(ActBowShoot, 83, 1) && !NextActionReady(ActBowShoot, 66, 2) && NextActionReady(ActBowShoot, 166, 2));
    static_assert(NextActionReady(ActGuardHit, 0, 0) && Urgent(15));
    static_assert(static_cast<unsigned>(HoldCode) + HoldCount <= 255 && HoldsSlate(Scope) && HoldsSlate(PadLook) && !HoldsSlate(Lock) && !HoldsSlate(PadSet));

}

int main() { return 0; }
