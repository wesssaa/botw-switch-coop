// Test van puzzle_names.hpp : welke kapotte dingen gedeeld en onthouden worden (static_assert ; namen uit ActorInfo 1.9.0).
// Bouwen met g++ (strncmp en strstr in een static_assert).
#include "../plugin/overlay/source/program/puzzle_names.hpp"

using namespace coop::puzzle_names;

// Schrijnmuren zonder eigen spelvlag : onthouden voor wie doodging of later binnenkomt.
static_assert(IsRemembered("DgnObj_WallCrack_A_01") && IsRemembered("DgnObj_BlockCrack_A") && IsRemembered("DgnObj_PillarCrack_C_02")
    && IsRemembered("BlockCrack4x4x4"));
static_assert(!IsRemembered("DgnObj_AncientReactor_B_01") && !IsRemembered("DgnObj_KibakoDungeon_040"));
// Vast decor zonder FldObj_ ervoor ; de muur die al kapot is hoort er niet bij.
static_assert(IsExtraDestructible("Obj_DLC_ShieldFenceSnow_A_M_01") && IsExtraDestructible("Obj_ShieldFenceWood_A_M_03")
    && IsExtraDestructible("TwnObj_HyruleCastleObject_Stanchion_A_01") && IsExtraDestructible("TwnObj_HyruleCastleObject_Wallcrack_Before_A_01")
    && !IsExtraDestructible("TwnObj_HyruleCastleObject_Wallcrack_After_A_01"));
static_assert(IsFarDecor("FldObj_PileLogs_A_01") && IsFarDecor("FldObj_BirdNest_A") && IsFarDecor("Obj_ShieldFenceWood_A")
    && !IsFarDecor("Obj_Plant_Weed_A") && !IsFarDecor("Enemy_Bokoblin_Junior"));

// Verhaal : de rots voor Yunobo blijft bij ieder staan tot hij hem zelf breekt ; de gewone rots ernaast niet.
static_assert(IsStoryObject(0x355bac9cu) && IsStoryObject(0x45b02830u) && !IsStoryObject(0x2e8e7451u) && !IsStoryObject(0));

int main() { return 0; }
