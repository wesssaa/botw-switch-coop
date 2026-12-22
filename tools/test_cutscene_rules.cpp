#include "../plugin/overlay/source/program/cutscene_rules.hpp"

using coop::cutscene::IsLocalQuestCutscene;

static_assert(IsLocalQuestCutscene("Demo154_1"));
static_assert(IsLocalQuestCutscene("Demo154_2"));
static_assert(IsLocalQuestCutscene("Demo145_0"));
static_assert(IsLocalQuestCutscene("Demo146_0"));
static_assert(IsLocalQuestCutscene("Demo146_1"));
static_assert(IsLocalQuestCutscene("Demo147_0"));
static_assert(IsLocalQuestCutscene("Demo148_0"));
static_assert(IsLocalQuestCutscene("Demo149_1"));
static_assert(IsLocalQuestCutscene("Demo139_0"));
static_assert(!IsLocalQuestCutscene("Demo136_0"));
static_assert(!IsLocalQuestCutscene("Demo154_10"));

using coop::cutscene::CanReplayForVisit;

static_assert(CanReplayForVisit(true, 5, 5, false));
static_assert(!CanReplayForVisit(false, 5, 5, false));
static_assert(CanReplayForVisit(false, 5, 5, true));
static_assert(!CanReplayForVisit(true, 5, 6, true));
static_assert(!CanReplayForVisit(true, 0, 0, false));
static_assert(!CanReplayForVisit(false, 5, 0, true));

using coop::cutscene::OnGreatPlateau;

static_assert(OnGreatPlateau(-447.7f, 193.0f, 1990.2f));   /* heiligdommen en toren van het Plateau */
static_assert(OnGreatPlateau(-672.5f, 186.1f, 1513.6f));
static_assert(OnGreatPlateau(-1435.4f, 350.6f, 1990.7f));
static_assert(OnGreatPlateau(-925.0f, 287.2f, 2320.2f));
static_assert(OnGreatPlateau(-560.0f, 267.2f, 1694.9f));
static_assert(!OnGreatPlateau(-1695.7f, 81.8f, 1701.0f));  /* heiligdommen vlak eromheen */
static_assert(!OnGreatPlateau(-1562.3f, 199.7f, 1309.8f));
static_assert(!OnGreatPlateau(-329.2f, 81.0f, 2600.1f));
static_assert(!OnGreatPlateau(87.0f, 135.5f, 1657.7f));

using coop::cutscene::NotNow;

static_assert(NotNow(true, false, false, false, true, false) == nullptr);
static_assert(NotNow(false, false, false, false, true, false) != nullptr);
static_assert(NotNow(true, true, false, false, true, false) != nullptr);
static_assert(NotNow(true, false, true, false, true, false) != nullptr);
static_assert(NotNow(true, false, false, true, true, false) != nullptr);
static_assert(NotNow(true, false, false, false, false, false) != nullptr);
static_assert(NotNow(true, false, false, false, true, true) != nullptr);

using coop::cutscene::CausedByPartner;
using coop::cutscene::ShortCamera;
using coop::cutscene::ShortCameraFor;

static_assert(ShortCameraFor("Demo040_0", "EnemyKillAll") == ShortCamera::CampChest);
static_assert(ShortCameraFor("Demo024_0", "EntryPoint0") == ShortCamera::Signal);
static_assert(ShortCameraFor("Demo024_1", "EntryPoint0") == ShortCamera::Signal);
static_assert(ShortCameraFor("Demo024_0", "NoSignalWait60SE") == ShortCamera::CameraOnly);
static_assert(ShortCameraFor("Demo024_0", "RemainsFire_Ball") == ShortCamera::None);    /* zet ook een vlag */
static_assert(ShortCameraFor("Demo024_0", "CDungeon026Entry1") == ShortCamera::None);   /* idem */
static_assert(ShortCameraFor("Demo024_0", "Dungeon008_1") == ShortCamera::None);        /* beweegt een bal */
static_assert(ShortCameraFor("Demo004_0", "EntryPoint0") == ShortCamera::None);

static_assert(CausedByPartner(0, 50000, 51000));
static_assert(!CausedByPartner(0, 0, 51000));
static_assert(!CausedByPartner(51000, 50000, 52000));   /* wij waren de laatste */
static_assert(!CausedByPartner(50000, 50500, 52000));   /* bijna tegelijk : allebei */
static_assert(CausedByPartner(40000, 50000, 52000));
static_assert(!CausedByPartner(0, 50000, 71000));       /* te lang geleden */
