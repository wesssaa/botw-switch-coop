// Compiler et exécuter sur l'hôte avec un compilateur C++17.
#include "../plugin/overlay/source/program/dialogue_rules.hpp"

#include <cassert>
#include <cstdio>
#include <cstring>

using coop::dialogue::IsConversation;
using coop::dialogue::MessageToken;
using coop::dialogue::NpcLabel;

static_assert(MessageToken("RitoUmayadoMini_HotRecipe"));
static_assert(MessageToken("talk03"));
static_assert(!MessageToken("../talk03"));
static_assert(!MessageToken("talk 03"));
static_assert(!MessageToken(""));

using coop::dialogue::RevealPermille;
using coop::dialogue::RevealUnknown;

// Une balise MSBT ne compte pas comme un caractere lu.
constexpr char16_t Tagged[] = { u'A', 0x0e, 0, 3, 2, 0x12, u'B', u'C' };
static_assert(RevealPermille(Tagged, 8, 0) == 0);
static_assert(RevealPermille(Tagged, 8, 2) == 333);
static_assert(RevealPermille(Tagged, 8, 7) == 666);
static_assert(RevealPermille(Tagged, 8, 8) == 1000);
static_assert(RevealPermille(Tagged, 5, 2) == RevealUnknown);
static_assert(RevealPermille(Tagged, 8, 9) == RevealUnknown);
constexpr char16_t Surrogate[] = { 0xd83c, 0xdf19, u'A' };
static_assert(RevealPermille(Surrogate, 3, 1) == 0);
static_assert(RevealPermille(Surrogate, 3, 2) == 500);

static bool Label(const char* flow, const char* entry, const char* expected) {
    char out[32];
    NpcLabel(flow, entry, out);
    return std::strcmp(out, expected) == 0;
}

int main() {
    using coop::dialogue::MatchesDialogueBank;
    char bludo[48];
    NpcLabel("Fire_Relic", "GoGoronCity_Npc_Goron006_Talk", bludo);
    assert(MatchesDialogueBank("Fire_Relic", bludo, "Npc_Goron006"));
    assert(MatchesDialogueBank("Fire_Relic", bludo, "Fire_Relic"));
    assert(!MatchesDialogueBank("Fire_Relic", bludo, "Npc_Goron020"));
    assert(!MatchesDialogueBank("Fire_Relic", bludo, "Npc_Goron006_Extra"));
    assert(!MatchesDialogueBank("", bludo, "Npc_Goron006"));
    // Conversations relevées dans les journaux d'essai.
    assert(IsConversation("Npc_Kakariko001", "Talk"));
    assert(IsConversation("Find_Impa", "Finish_Npc_Kakariko005_Talk"));
    assert(IsConversation("Water_Relic", "Step2_Npc_Zora004_Talk"));
    assert(IsConversation("Find_Impa", "Kakariko002_FirstTalk_Front"));
    // Voyageurs (essai talk01 : Kanny), salutations et marchands (RomFS 1.9.0).
    assert(IsConversation("Npc_Road_005", "RetMSG_Taba_00"));
    assert(IsConversation("Npc_Road_005", "MSG_Taba_01"));
    assert(IsConversation("Npc_oasis002", "hello"));
    assert(IsConversation("Npc_goron002", "ClerkAsk"));
    assert(Label("Npc_Road_005", "RetMSG_Taba_00", "Npc_Road_005"));
    // Échanges ambiants entre PNJ et repos des voyageurs : pas une conversation.
    assert(!IsConversation("Npc_HighMountain013", "NearActorsTalk"));
    assert(!IsConversation("Npc_Attacked_002", "MeetingNear"));
    assert(!IsConversation("Npc_Road_001", "Rest"));
    // Remarques de proximité, cinématiques, souvenirs, événements de carte : pas une conversation.
    assert(!IsConversation("Npc_Zora011", "Near"));
    assert(!IsConversation("GotoZoraVillage", "Ready_Npc_Zora036_Near"));
    // rdn2 : la scène déjà vue conditionne le dialogue de Yunobo.
    constexpr auto yunobo = "NorthMine_Npc_Goron020_IsPlayed_Demo175_0_Talk";
    assert(IsConversation("Fire_Relic", yunobo));
    assert(Label("Fire_Relic", yunobo, "Npc_Goron020"));
    assert(IsConversation("Fire_Relic", "Storage_Npc_Goron020_IsPlayed_Demo175_0_Talk"));
    assert(!IsConversation("Demo175_0", yunobo));
    assert(!IsConversation("Fire_Relic", "NorthMine_Npc_Goron020_IsPlayed_Demo175_0_Near"));
    assert(!IsConversation("Fire_Relic", "Npc_Goron020_IsPlayed_Demo175_0_Talk_Demo006_0"));
    assert(!IsConversation("Fire_Relic", "Npc_Goron020_IsPlayed_Demo175_0_TalkExtra"));
    assert(!IsConversation("Fire_Relic", "Npc_Goron020_IsPlayed_Demo_0_Talk"));
    assert(!IsConversation("Fire_Relic", "Npc_Goron020_IsPlayed_Demo175__Talk"));
    assert(!IsConversation("Fire_Relic", "IsPlayed_Demo175_0_Talk"));
    assert(!IsConversation("RememberTag", "Talk_Demo137_0"));
    assert(!IsConversation("Demo025_0", "Talk"));
    assert(!IsConversation("HyruleCastle", "BossRoom0"));
    assert(!IsConversation("Npc_King_Parasail002", "Appear"));
    assert(!IsConversation("", "Talk"));
    assert(!IsConversation(nullptr, "Talk"));

    assert(Label("Find_Impa", "Finish_Npc_Kakariko005_Talk", "Npc_Kakariko005"));
    assert(Label("Water_Relic", "Step2_Npc_Zora004_Talk", "Npc_Zora004"));
    assert(Label("Npc_Kakariko001", "Talk", "Npc_Kakariko001"));
    assert(Label("Find_Impa", "Kakariko002_FirstTalk_Front", "Find_Impa"));
    char small[8];
    NpcLabel("Npc_Kakariko001", "Talk", small);
    assert(std::strcmp(small, "Npc_Kak") == 0);   // tronqué, toujours terminé
    std::puts("regles des dialogues : OK");
    return 0;
}
