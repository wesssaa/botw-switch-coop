#include "remote_actor.hpp"
#include "rune_share.hpp"

#include "anim_state.hpp"
#include "champion_fx.hpp"
#include "clock.hpp"
#include "config.hpp"
#include "cutscene.hpp"
#include "game.hpp"
#include "leftovers.hpp"
#include "gear.hpp"
#include "vehicle.hpp"
#include "horse.hpp"
#include "weapons.hpp"
#include "parked.hpp"
#include "puppet_look.hpp"
#include "puppet_fall.hpp"
#include "puppet_pose.hpp"
#include "pops.hpp"
#include "session.hpp"
#include "status.hpp"
#include "warp_look.hpp"

#include "lib.hpp"
#include <lib/log/logger_mgr.hpp>

#include <atomic>
#include <cmath>
#include <cstdint>
#include <cstring>

namespace coop::remote_actor {

    namespace {

        /*
         * Acteur utilise pour representer le joueur distant :
         * - CoopPlayer : Link sans physique, ajoute par la RomFS du mod (tools/build_puppet.py,
         *   genere depuis les fichiers de l'utilisateur) ;
         * - repli : Npc_Kakariko003, un PNJ du jeu (nom present dans l'executable 1.9.0), si
         *   CoopPlayer n'est pas installe ou n'apparait pas.
         */
        constexpr const char* PuppetName = "CoopPlayer";
        constexpr const char* FallbackName = "Npc_Kakariko003";
        /* Copies du Link (tools/build_puppet.py, NOTES 5.55), essayees a tour de role quand le jeu
           refuse un nom : il peut refuser CoopPlayer pour toute la session (etat 3 des la 1re image). */
        constexpr const char* PuppetNames[] = { PuppetName, "CoopPlayer2", "CoopPlayerS" };
        constexpr int PuppetVariants = sizeof(PuppetNames) / sizeof(PuppetNames[0]);
        int s_PuppetVariant = 0;
        const char* ActorName = PuppetName;
        bool IsPuppet() { return ActorName != FallbackName; }
        const char* NextPuppetName() {
            s_PuppetVariant = (s_PuppetVariant + 1) % PuppetVariants;
            return PuppetNames[s_PuppetVariant];
        }
        /* CoopPlayer installe mais pas apparu (vu sous forte charge, essais cc1 et vr2) : on le
           redemande ; repli sur le PNJ seulement apres ce nombre d'echecs de suite. */
        constexpr int PuppetRetries = 4;
        int s_PuppetFailures = 0;

        /* Destructions rapides de suite (personnage retire par le jeu moins de QuickDeathFrames images apres sa
           creation) et image avant laquelle on ne le recree pas (voir l'etat Alive). */
        constexpr std::uint64_t QuickDeathFrames = 90;
        int s_QuickDeaths = 0;
        std::uint64_t s_AliveSince = 0;
        std::uint64_t s_IdleUntil = 0;

        /* PNJ de repli en place : le Link est redemande a cote toutes les UpgradeEvery images ; s'il
           apparait, il remplace le PNJ (essai bw5 : 4 echecs de suite juste apres un voyage, puis le
           PNJ restait pour toute la session). */
        constexpr std::uint64_t UpgradeEvery = 2700;   /* 90 s a 30 images/s */
        std::uint64_t s_UpgradeFrame = 0;              /* demande en cours (0 : aucune) */
        std::uint64_t s_UpgradeLast = 0;
        float s_UpgradePos[3] = {};

        /* Le PNJ de repli disparait (partenaire parti, acteur detruit) : a la prochaine creation,
           on redonne sa chance au Link s'il est installe. */
        void RetryPuppet() {
            if (ActorName == FallbackName && coop::config::g_PuppetInstalled.load(std::memory_order_acquire) == 1) {
                ActorName = PuppetNames[s_PuppetVariant];
                s_PuppetFailures = 0;
            }
            s_UpgradeFrame = 0;
        }

        /*
         * Interpolation : les etats arrivent a 10 Hz. On affiche le joueur distant
         * avec un retard fixe, entre les deux derniers etats recus, pour lisser le
         * mouvement.
         */
        /* Pantin cache le temps de poser ses vetements (gear::Dressed). */
        std::uint64_t s_DressFrame = ~0ull, s_DressMs = 0; /* voor de pop van s_AliveSince wachten we sinds dan */
        bool s_WasDressed = false;                          /* had hij alles al eens aan, dan verdwijnt hij niet meer */
        constexpr float DressHideDepth = 30.0f;
        bool s_Dressing = false;
        /* De vertraging volgt het gemeten ontvangstritme (interp.hpp) : gemiddelde tussentijd + 2x de
           schommeling, tussen 40 en 150 ms. Een oudere partner (10-20 Hz) komt vanzelf hoger uit. */
        float s_DelayMs = 100.0f;
        coop::interp::Blend s_Blend;
        coop::interp::SteadyClock s_Clock; /* een stap per beeld (OnFrame) */
        double s_ShowMs = 0.0;
        bool s_WasAhead = false;
        std::uint64_t s_AheadUpdates = 0, s_AheadTrack = 0, s_AheadFrame = 0;
        std::uint64_t s_Ahead = 0; /* vooruitgerekende beelden */
        float s_AvgIntervalMs = 0.0f; /* pour le journal : retard courant */
        /* Au-dela, on considere le dernier etat comme fige (pas d'extrapolation). */
        constexpr std::uint64_t StaleAfterMs = 2000;
        /* Au-dela de cette distance du joueur local, on ne cree pas l'acteur distant : reglage
           partner_range= (500 m par defaut, config.hpp ; 250 m avant le 2026-12-22 ; 120 m avant le 2026-11-15, NOTES 5.61). */

        enum class State {
            WaitingForPlayer, /* le joueur local n'est pas encore en jeu */
            Idle,             /* pas d'acteur, on attend d'avoir un etat distant */
            Requested,        /* creation demandee, en attente */
            Alive,            /* acteur cree, on le deplace */
        };

        State s_State = State::WaitingForPlayer;
        std::uintptr_t s_Actor = 0;
        std::uint32_t s_ActorId = 0;        /* leftovers.hpp */
        int s_Missing = 0;
        float s_RequestPos[3] = { 0, 0, 0 };
        int s_LastBodyRc = 1;
        int s_LastAttentionRc = 0;
        std::uint64_t s_Frames = 0;
        std::uint64_t s_InGameFrames = 0;
        std::uint64_t s_RequestFrame = 0;
        /*
         * Vooraf laden : het spel laadt voor de pop elk reeksbestand apart (ActorParamMgr), de eerste keer duurt dat seconden.
         * De aanvraag begint daarom zodra er een partner in de partij is, ook als hij ver weg of in een heiligdom is. Een
         * acteur met een handvat blijft slapen en onzichtbaar tot ReleaseAndWakeActor : pas als de pop echt nodig is.
         */
        std::uint64_t s_RequestMs = 0;
        std::uint64_t s_ReadyFrame = 0;        /* beeld waarop hij klaar was met laden (0 : nog bezig) */
        bool s_RequestEarly = false;
        int s_Loads = 0;                       /* geladen poppen sinds de start van het spel */
        /* Noodgrens voor een aanvraag die niet klaar en niet geweigerd is ; daarna dezelfde naam opnieuw. */
        constexpr std::uint64_t PuppetLoadLimit = 3600;
        /*
         * Herstel van een aanvraag die niets oplevert (klaar maar niet te wekken, nooit klaar, geweigerd). De eerste keer meteen
         * opnieuw, zoals altijd ; daarna oplopend wachten (1, 2, 4, 8, 16, 30 s). Vanaf de derde keer onder een andere naam, en na
         * RecoverRetries keer de gewone NPC : die is tenminste te zien, en Link vervangt hem weer (UpgradeEvery). Alleen vooraf
         * (vroeg) mislukt : alleen wachten, en dat houdt op zodra de partner in de buurt komt.
         */
        constexpr int RecoverRetries = 5;
        int s_Failures = 0;              /* mislukte aanvragen op rij, sinds er weer een pop stond */
        bool s_WaitEarly = false;        /* het wachten komt van een aanvraag vooraf */
        std::uint64_t s_AsleepFrames = 0; /* pop bestaat, maar het spel laat hem slapen (onzichtbaar) */

        void Recover(const char* why, int status, bool early) {
            s_Failures = s_WaitEarly && !early ? 1 : s_Failures + 1;
            s_WaitEarly = early;
            const int shift = s_Failures - 1 < 5 ? s_Failures - 1 : 5;
            const std::uint64_t wait = shift == 5 ? 900 : 30ull << shift;
            s_IdleUntil = s_Frames + wait;
            const char* from = ActorName;
            if (!early && s_Failures >= 3) {
                if (!IsPuppet()) {
                    if (coop::config::g_PuppetInstalled.load(std::memory_order_acquire) == 1)
                        ActorName = NextPuppetName();
                } else if (s_Failures % RecoverRetries == 0) {
                    ActorName = FallbackName;
                } else {
                    ActorName = NextPuppetName();
                }
            }
            if (s_Failures <= 6 || s_Failures % 20 == 0)
                Logging.Log("[botw-coop] externe acteur : \"%s\" %s (status %d, mislukking %d op rij%s), over %lu beelden opnieuw als \"%s\"",
                    from, why, status, s_Failures, early ? ", vooraf" : "", wait, ActorName);
        }

        bool s_LayoutLogged = false;
        /*
         * Creation avec poignee (NOTES 5.55) : sans poignee, le Link n'apparaissait souvent jamais
         * (52 journaux sur 181) sans que rien ne le signale ; avec, l'etat de l'unite de creation se
         * lit (BaseProcUnit::Status de la decomp : 1 en cours, 2 pret, 3 pas d'acteur, 5 annule) et
         * l'acteur pret est reveille par releaseAndWakeProc (le jeu endort un acteur a poignee).
         */
        coop::game::ActorHandle s_Handle;
        std::uint64_t s_TargetTrack = 0;
        int s_HandleStatus = -2;

        /* Meting voor de speltest : tekent het spel de pop op deze afstand ? Bit 8 van +0x524 zet het spel als de acteur dat beeld
           echt in de scene kwam (main+0x1528af0) ; +0x598 is zijn LOD-stand, met +0x1c : 0 dichtbij, 1 zichtbaar, 2 buiten
           beeld, 3 en 5 te ver, 4 achter iets. Alleen lezen. */
        void LogDrawn(std::uintptr_t actor, float distance) {
            static int s_Lines = 0;
            if (s_Lines >= 400 || !coop::game::CanReadMemory(actor, 0x5a0))
                return;
            s_Lines++;
            const auto at = [](std::uintptr_t p) { return *reinterpret_cast<const std::uint32_t*>(p); };
            const auto lod = *reinterpret_cast<const std::uintptr_t*>(actor + 0x598);
            const bool lodOk = coop::game::CanReadMemory(lod, 0x20);
            Logging.Log("[botw-coop] externe acteur : op %.0f m, getekend %s, lod-stand %d (vlaggen %x), acteur %x/%x, dekking %.2f/%.2f",
                static_cast<double>(distance), (at(actor + 0x524) & 0x100) != 0 ? "ja" : "nee", lodOk ? static_cast<int>(at(lod + 0x1c)) : -1,
                lodOk ? at(lod + 8) : 0, at(actor + 0x518), at(actor + 0x524),
                static_cast<double>(*reinterpret_cast<const float*>(actor + 0x4e8)), static_cast<double>(*reinterpret_cast<const float*>(actor + 0x4ec)));
        }

        /*
         * De partner blijft staan, ook als hij heel dicht bij ons is of als wij een gesprek of filmpje hebben (speelsessie
         * 28-12-2026 : hij verdween steeds even, want hij werd weggehaald en opnieuw gemaakt, met tot 1,6 s laden). Alleen wie tijdens
         * een eigen gesprek of filmpje zo goed als in onze Link staat, zou het beeld vullen : die zakt zolang onder de grond, zoals bij
         * het aankleden, en is meteen terug.
         */
        constexpr float EventHideM = 1.2f, EventShowM = 1.8f, EventHeightM = 2.0f;
        constexpr std::uint64_t ShowDelayFrames = 3;
        std::uint64_t s_ShowAfter = 0;
        bool s_Hidden = false;
        std::uint64_t s_HideSince = 0;
        std::uint32_t s_HideLogs = 0;

        /* Mesures pour le log. */
        float s_LastWritten[3] = { 0, 0, 0 };
        bool s_HasWritten = false;
        std::uint64_t s_Writes = 0;
        std::uint64_t s_GameMoved = 0;
        std::uint64_t s_Separated = 0;
        std::uint64_t s_Interpolated = 0; /* images placees entre deux echantillons */
        std::uint64_t s_Held = 0;         /* images placees sur le dernier echantillon */
        float s_MaxStepSq = 0.0f;         /* plus grand deplacement applique en une image */

        /*
         * Sequence du pantin d'apres le mouvement du joueur distant (deux derniers etats recus).
         * Seuils de vitesse : choix, pas des mesures du jeu. Noms : ASList de CoopPlayer
         * (tools/build_puppet.py).
         */
        const char* s_Sequence = nullptr;      /* derniere sequence demandee */
        const char* s_Candidate = nullptr;     /* sequence vue aux images precedentes */
        int s_CandidateFrames = 0;
        int s_SequenceRetries = 0;
        std::uint64_t s_SequenceFrame = 0;
        std::uint64_t s_SequenceChanges = 0;

        /* Laatste gemeten beweging en de stand waar die bij hoort (als er even geen meting is). */
        coop::puppet_pose::Input s_LastMove;
        std::uint64_t s_ShotUntil = 0, s_DrawUntil = 0, s_LoadUntil = 0; /* boog : net geschoten / gespannen / pijl gepakt (spel-ms) */
        int s_Lean = 0, s_Slope = 0, s_Curve = 0, s_Rise = 0; /* bocht en helling van het vorige beeld (puppet_pose.hpp) */
        int s_Pitch = 0; /* boog omhoog of omlaag (puppet_pose.hpp, BowPitch) */
        int s_Aim = 0; /* waar hij rijdend heen richt (puppet_pose.hpp, AimSector) */
        bool s_FrozeLow = false; /* hurkte toen hij bevroor */
        bool s_PredictedGuard = false; /* laatste eigen treffer als GuardHit voorspeld */

        /* Snelheid van de partner over ~150 ms historie (vlak en verticaal, m/s). Sinds nl.7.5 komen de poses in pakketjes :
           twee buren kunnen 1 ms uit elkaar liggen (absurde snelheid), daarom een ouder punt. Vals als het niet te meten is. */
        bool RemoteVelocity(float& flat, float& vy, float* dxOut = nullptr, float* dzOut = nullptr, float* turnOut = nullptr) {
            coop::session::Sample hist[coop::session::RemotePlayer::Ring];
            std::uint64_t histUpdates = 0;
            const int n = coop::session::g_Remote.History(hist, histUpdates);
            if (n < 2)
                return false;
            const auto& newest = hist[n - 1];
            int from = n - 2;
            while (from > 0 && newest.m_TimeMs - hist[from].m_TimeMs < 150)
                from--;
            const auto& older = hist[from];
            if (newest.m_TimeMs <= older.m_TimeMs || newest.m_TimeMs - older.m_TimeMs < 40
                || newest.m_TimeMs - older.m_TimeMs > 1000)
                return false;
            const float dt = static_cast<float>(newest.m_TimeMs - older.m_TimeMs) / 1000.0f;
            const float dx = newest.m_Mtx[3] - older.m_Mtx[3];
            const float dy = newest.m_Mtx[7] - older.m_Mtx[7];
            const float dz = newest.m_Mtx[11] - older.m_Mtx[11];
            if (coop::interp::Jumped(std::sqrt(dx * dx + dy * dy + dz * dz), newest.m_TimeMs - older.m_TimeMs))
                return false;
            flat = std::sqrt(dx * dx + dz * dz) / dt;
            vy = dy / dt;
            if (dxOut != nullptr)
                *dxOut = dx;
            if (dzOut != nullptr)
                *dzOut = dz;
            if (turnOut != nullptr) {
                /* Draaisnelheid (rad/s, links positief) uit zijn kijkrichting : kolom 2, zoals in HitDirection. */
                const float ax = older.m_Mtx[2], az = older.m_Mtx[10], bx = newest.m_Mtx[2], bz = newest.m_Mtx[10];
                *turnOut = std::atan2(bx * az - bz * ax, ax * bx + az * bz) / dt;
            }
            return true;
        }

        /* Speltijd in ms : beelden x 1000 / 30. Wachttijden van clips hierin, anders brak de mod een clip bij lage
           beeldsnelheid halverwege af ("stopt opeens abrupt", speltest 21-12-2026). */
        std::uint64_t GameMs() { return s_Frames * 1000 / 30; }

        /* Vaste tekst voor een samengestelde reeksnaam : UpdateSequence en horse.cpp vergelijken adressen. */
        const char* Intern(const coop::puppet_pose::Pose& pose) {
            constexpr int Names = 1536, Size = 24;
            static char s_Names[Names][Size] = {};
            static int s_Count = 0, s_Last = 0;
            char name[Size];
            if (!coop::puppet_pose::Join(name, sizeof(name), pose))
                return "Wait";
            if (s_Count > 0 && std::strcmp(s_Names[s_Last], name) == 0)
                return s_Names[s_Last];
            for (int i = 0; i < s_Count; i++)
                if (std::strcmp(s_Names[i], name) == 0)
                    return s_Names[s_Last = i];
            if (s_Count == Names)
                return "Wait";
            std::memcpy(s_Names[s_Count], name, Size);
            return s_Names[s_Last = s_Count++];
        }

        [[maybe_unused]] void LogPitch(int level, float up) {
            static int s_Count = 0;
            if (++s_Count <= 20)
                Logging.Log("[botw-coop] pop : boog %s (stand %d, boog wijst %.0f graden)", level > 0 ? "omhoog" : "omlaag", level,
                    static_cast<double>(std::asin(std::fmax(-1.0f, std::fmin(1.0f, up))) * 57.29578f));
        }

        const char* WantedSequence() {
#ifdef COOP_TEST_SPAWN
            /* Essai sans joueur distant : chaque sequence 4 s a tour de role. */
            static const char* const all[] = { "Wait", "Walk", "Run", "Dash", "Fall", "Glide", "Swim", "SwimWait",
                                               "SwimDash", "Climb", "ClimbWait", "Surf", "CutS1", "CutS2", "CutS3", "CutSF",
                                               "CutDash", "CutFall", "CutJump", "Aim", "Shot", "Jump", "GuardJust" };
            return all[(s_Frames / 120) % (sizeof(all) / sizeof(all[0]))];
#else
            coop::session::Sample prev, last;
            std::uint64_t updates = 0;
            if (!coop::session::g_Remote.Snapshot(prev, last, updates) || updates < 2)
                return "Wait";
            const std::uint8_t told = coop::anim_state::g_Remote.load();
            /* Ladder omhoog : linker- en rechterstap om en om (Player_LadderUp kiest op de voet die hoger staat). */
            if (told == coop::anim_state::LadderUp)
                return (s_Frames / 11) % 2 == 0 ? "LadderL" : "LadderR";
            coop::puppet_pose::Input in;
            float dx = 0.0f, dz = 0.0f, turn = 0.0f;
            if (coop::clock::NowMs() - last.m_TimeMs > 1000) {
                /* lang niets gehoord : stil */
            } else if (RemoteVelocity(in.m_Flat, in.m_Vy, &dx, &dz, &turn)) {
                /* Vooruit = de z-as van zijn matrix, links = de x-as (zie HitDirection), als deel van zijn vlakke beweging. */
                if (const float len = std::sqrt(dx * dx + dz * dz); len > 0.001f) {
                    in.m_Forward = (dx * last.m_Mtx[2] + dz * last.m_Mtx[10]) / len;
                    in.m_Left = (dx * last.m_Mtx[0] + dz * last.m_Mtx[8]) / len;
                }
                in.m_Lean = s_Lean = coop::puppet_pose::Lean(s_Lean, turn);
                in.m_Curve = s_Curve = coop::puppet_pose::Curve(s_Curve, turn);
                in.m_Slope = s_Slope = coop::puppet_pose::Slope(s_Slope, in.m_Flat, in.m_Vy);
                s_LastMove = in;
                s_LastMove.m_State = told;
            } else if (s_LastMove.m_State == told) {
                in = s_LastMove;
            }
            in.m_State = told;
            in.m_Hold = coop::anim_state::g_RemoteHold.load(std::memory_order_relaxed);
            in.m_Melee = coop::anim_state::g_RemoteMelee.load(std::memory_order_relaxed);
            in.m_Burning = coop::weapons::RemoteWeaponBurns();
            in.m_Rise = s_Rise = coop::puppet_pose::Rise(s_Rise, coop::rune_share::RemoteHeldRise());
            in.m_Shot = GameMs() < s_ShotUntil;
            in.m_Drawing = GameMs() < s_DrawUntil;
            in.m_Loading = GameMs() < s_LoadUntil;
            {
                const bool riding = coop::puppet_pose::Riding(told) || told == coop::anim_state::ZoraRide;
                float bow[3], dir[3];
                bool inHand = false;
                if (!in.m_Drawing && !in.m_Shot && in.m_Hold != coop::anim_state::HoldRideAim && in.m_Hold != coop::anim_state::HoldSurfAim
                    && in.m_Hold != coop::anim_state::HoldAirAim && told != coop::anim_state::Aim && told != coop::anim_state::SneakAim) {
                    s_Aim = s_Pitch = 0;
                } else if (coop::weapons::RemoteBowAt(bow, dir, inHand)) {
                    /* Tijdens het schot zwaait de boog zelf : dan blijft de hoek van het richten. */
                    if (!in.m_Shot && inHand) {
                        const int before = s_Pitch;
                        s_Pitch = coop::puppet_pose::BowPitch(before, std::asin(std::fmax(-1.0f, std::fmin(1.0f, dir[1]))) * 57.29578f);
                        if (s_Pitch != 0 && before == 0)
                            LogPitch(s_Pitch, dir[1]);
                    }
                    /* Schuin omhoog of omlaag komt zijn hand dichter bij zijn lijf : dan zegt alleen de richting van de boog nog iets. */
                    if (!riding)
                        s_Aim = 0;
                    else if (s_Pitch != 0 && dir[0] * dir[0] + dir[2] * dir[2] > 0.3f * 0.3f)
                        s_Aim = in.m_Shot ? s_Aim : coop::puppet_pose::AimSector(s_Aim, std::atan2(dir[0], dir[2]) * 57.29578f + coop::puppet_pose::BowAxisRight - 18.0f);
                    else if (coop::puppet_pose::BowDrawnAt(bow[0], bow[1], bow[2]))
                        s_Aim = coop::puppet_pose::AimSector(s_Aim, std::atan2(bow[0], bow[2]) * 57.29578f);
                }
            }
            in.m_Aim = s_Aim;
            in.m_Pitch = s_Pitch;
            in.m_Low = s_FrozeLow;
            /* Wij maken een zelfportret en hij staat er gewoon bij : hij doet mee. Alleen bij ons te zien. */
            if (coop::config::g_Gestures && told == coop::anim_state::Ground && in.m_Hold == coop::anim_state::HoldNone && in.m_Flat < coop::puppet_pose::Still
                && coop::anim_state::Shown() == coop::anim_state::SelfCam) {
                coop::game::PlayerState me;
                if (coop::game::ReadPlayer(me) && std::hypot(last.m_Mtx[3] - me.m_Pos[0], last.m_Mtx[11] - me.m_Pos[2]) < 5.0f)
                    return "PhotoPose";
            }
            return Intern(coop::puppet_pose::Choose(in));
#endif
        }

        /* Action ponctuelle du partenaire (attaque, tir, saut, parade ; NOTES 5.59) en cours de lecture. */
        std::uint32_t s_ActionSeen = 0;
        std::uint64_t s_ActionUntilMs = 0; /* in spel-ms (GameMs) : clips lopen per beeld, bij 15 beelden/s half zo snel */
        /* Zoveel reeksen en acties altijd in het log, daarna alleen nieuwe namen. De testbouw telt mee met animproef.sh. */
#ifdef COOP_TEST_KIT
        constexpr std::uint32_t LogAlways = 4000;
#else
        constexpr std::uint32_t LogAlways = 50;
#endif
        std::uint32_t s_ActionsPlayed = 0;
        bool s_HorseRestart = false;       /* paard net verschenen : ruiter en paard samen opnieuw laten beginnen */


        /* Geraakt worden (21-12-2026) : de clips van het spel per richting (Player_DamageS/M/L, Player_DamageLStand :
           Nml_Damage_<S|M|L>_<F|B|L|R>, build_puppet.py). Richting : 0 voor, 1 achter, 2 links, 3 rechts. */
        constexpr const char* DamageNames[3][4] = {
            { "DamageS_F", "DamageS_B", "DamageS_L", "DamageS_R" },
            { "DamageM_F", "DamageM_B", "DamageM_L", "DamageM_R" },
            { "DamageL_F", "DamageL_B", "DamageL_L", "DamageL_R" },
        };
        constexpr const char* DownNames[4] = { "Down_F", "Down_B", "Down_L", "Down_R" };
        constexpr const char* GetUpNames[4] = { "GetUp_F", "GetUp_B", "GetUp_L", "GetUp_R" };
        constexpr const char* DamageBase[3] = { "DamageS", "DamageM", "DamageL" };
        /* Duur van de clips (Player_Animation.sbfres : Nml_Damage_S 18, M 27 beelden), in spel-ms (30 beelden/s). */
        constexpr int HoldMs[3] = { 600, 900, 900 };
        /* DamageL kan de pop niet goed tonen : die clip leunt op de draaiing van het lichaam door het spel ; bij de pop bleef
           Link opgerold staan (speltest 21-12-2026, ook gefilmd). Een zware klap begint daarom met de flinke wankel van DamageM ;
           meldt de partner dat hij echt neergaat (ACT 14), dan valt de pop daaruit (puppet_fall.hpp). */
        constexpr int HeavyLevel = 1;
        constexpr int ActDamageS = 12, ActDamageL = 14, ActDead = 15, ActGetUp = 16;

        /* Voorspelde reactie op onze eigen treffer (PredictHitReaction, kan uit een andere draad komen). */
        std::atomic<std::uint32_t> s_HitReq { 0 };
        std::atomic<int> s_HitLevel { 0 };
        std::atomic<int> s_HitWindowMs { 0 }; /* 0 : standaard (1500 ms, zwaar 3500 ms) */
        std::atomic<float> s_HitFrom[3] = { 0.0f, 0.0f, 0.0f };
        std::uint32_t s_HitSeen = 0;
        std::uint64_t s_OwnReactionUntilMs = 0; /* zolang : damage-codes van de partner zelf niet nog eens spelen */
        std::uint64_t s_GetUpAtMs = 0;
        std::uint64_t s_DownAtMs = 0;
        std::uint64_t s_LastOwnHitMs = 0; /* laatste eigen treffer die een clip startte */
        int s_LastOwnHitShown = -1;
        int s_LastDirection = 0;
        bool s_Down = false; /* partner dood (tot opstaan of DeadDownMs) : geen nieuwe geraakt-animaties */
        constexpr std::uint64_t DeadDownMs = 8000; /* dood : zo lang liggen, dan opstaan (fee, of spel herladen) */

        /* Waar de klap vandaan komt, gezien vanuit de pop (matrix 3x4 van de partner : kolom 2 = voor, kolom 0 = links). */
        int HitDirection(const float* mtx, const float from[3]) {
            const float dx = from[0] - mtx[3], dz = from[2] - mtx[11];
            const float f = dx * mtx[2] + dz * mtx[10];
            const float l = dx * mtx[0] + dz * mtx[8];
            if (std::fabs(f) >= std::fabs(l))
                return f >= 0.0f ? 0 : 1;
            return l >= 0.0f ? 2 : 3;
        }

        /* Richting voor een damage-code van de partner zelf : vanaf ons als we dichtbij staan, anders van voren. */
        int DirectionFromLocal() {
            coop::session::Sample prev, last;
            std::uint64_t updates = 0;
            coop::game::PlayerState me;
            if (!coop::session::g_Remote.Snapshot(prev, last, updates) || !coop::game::ReadPlayer(me) || me.m_PlayerActor == 0)
                return 0;
            const float at[3] = { last.m_Mtx[3], last.m_Mtx[7], last.m_Mtx[11] };
            float from[3] = { me.m_Pos[0], me.m_Pos[1], me.m_Pos[2] };
            coop::pops::NearestAttacker(at, coop::session::g_Remote.Id(), from);
            const float dx = from[0] - at[0], dz = from[2] - at[2];
            if (dx * dx + dz * dz > 8.0f * 8.0f)
                return 0;
            return HitDirection(last.m_Mtx, from);
        }

        /* Doodgaan (21-12-2026) : Nml_Die heeft de draaiing van het lichaam niet (die geeft het spel aan Link) ; zonder die
           draaiing stond de pop "opgerold" rechtop (gefilmd). Daarom kantelt de mod de pop zelf achterover op de grond
           (TiltLying). Opstaan begint in de clip al liggend : zie puppet_fall::Reviving. Hoek in graden, in speltijd (GameMs). */
        constexpr float TiltLying = 90.0f;
        constexpr std::uint64_t DieTiltDelayMs = 250, DieTiltMs = 550, GetUpHoldMs = 1500;
        float s_TiltFrom = 0.0f, s_TiltTo = 0.0f, s_Tilt2To = 0.0f;
        std::uint64_t s_TiltStartMs = 0, s_TiltMs = 0, s_Tilt2StartMs = 0, s_Tilt2Ms = 0; /* tweede stap (0 : geen) */
        /* Nml_Die (77 beelden) : valt achterover, het lichaam ligt plat na ~1 s, daarna komt het bovenlijf ~35 graden
           omhoog (gefilmd 21-12-2026) ; de tweede stap kantelt dat mee terug naar de grond. */
        constexpr float TiltDead = 112.0f;
        constexpr std::uint64_t DeadTilt2DelayMs = 1000, DeadTilt2Ms = 600;
        bool s_Lying = false; /* de pop ligt (dood) : opstaan met de clip */

        void StartTilt(float to, std::uint64_t delayMs, std::uint64_t durationMs, float from);

        /* Zwaar geraakt en opstaan (puppet_fall.hpp). */
        enum class FallPart : std::uint8_t { None, Falling, Down, Reviving };
        FallPart s_Fall = FallPart::None;
        int s_FallDirection = 0, s_FallOffFeet = 0;
        bool s_FallUpAsked = false; /* de partner staat al op (ACT 16) */
        std::uint64_t s_FallSince = 0; /* spel-ms */
        float s_ReviveFrom = 0.0f;
        coop::puppet_fall::Lean s_LeanFrom {};

        coop::puppet_fall::Lean CurrentLean() {
            const int ms = static_cast<int>(GameMs() - s_FallSince);
            switch (s_Fall) {
                case FallPart::Falling: return coop::puppet_fall::Falling(ms, s_FallDirection);
                case FallPart::Down: return coop::puppet_fall::Settling(ms, s_FallDirection);
                case FallPart::Reviving: return coop::puppet_fall::Reviving(ms, s_ReviveFrom);
                default: return coop::puppet_fall::Letting(ms, s_LeanFrom);
            }
        }
        bool Fallen() { return s_Fall == FallPart::Falling || s_Fall == FallPart::Down; }
        void SetFall(FallPart part) {
            if (part == FallPart::None)
                s_LeanFrom = CurrentLean(); /* vandaar weer recht */
            s_Fall = part;
            s_FallSince = GameMs();
        }

        /* Oplossen en verschijnen bij een teleport (warp_look.hpp). */
        coop::warp_look::Pop s_Look;
        bool s_LookOut = false; /* vorige beeld : aan het oplossen of weg */
        bool s_Arrives = false;             /* hij was er niet of sprong van ver : de volgende pop verschijnt met lichtdraden */
        bool s_HadTarget = false;
        float s_LastTarget[3] = {};         /* ook zonder pop */

        float CurrentTilt() {
            const std::uint64_t now = s_Frames * 1000 / 30;
            if (s_Tilt2Ms != 0 && now >= s_Tilt2StartMs) {
                float t = static_cast<float>(now - s_Tilt2StartMs) / static_cast<float>(s_Tilt2Ms);
                if (t >= 1.0f)
                    return s_Tilt2To;
                t = t * t * (3.0f - 2.0f * t);
                return s_TiltTo + (s_Tilt2To - s_TiltTo) * t;
            }
            if (now <= s_TiltStartMs || s_TiltMs == 0)
                return now <= s_TiltStartMs ? s_TiltFrom : s_TiltTo;
            float t = static_cast<float>(now - s_TiltStartMs) / static_cast<float>(s_TiltMs);
            if (t >= 1.0f)
                return s_TiltTo;
            t = t * t * (3.0f - 2.0f * t);
            return s_TiltFrom + (s_TiltTo - s_TiltFrom) * t;
        }

        void StartTilt(float to, std::uint64_t delayMs, std::uint64_t durationMs, float from) {
            s_TiltFrom = from;
            s_TiltTo = to;
            s_TiltStartMs = s_Frames * 1000 / 30 + delayMs;
            s_TiltMs = durationMs;
            s_Tilt2Ms = 0;
        }

        void ResetTilt() {
            s_TiltFrom = s_TiltTo = 0.0f;
            s_TiltStartMs = s_TiltMs = s_Tilt2StartMs = s_Tilt2Ms = 0;
            s_Tilt2To = 0.0f;
            s_Lying = false;
            s_Fall = FallPart::None;
            s_LeanFrom = {};
            s_FallUpAsked = false;
            s_FallOffFeet = 0;
        }

        /* Draait de 3x3 van mtx om de eigen x-as (rechts), om de voeten : boven gaat naar achteren. */
        void ApplyTilt(float* mtx, float degrees) {
            if (degrees == 0.0f)
                return;
            const float a = degrees * 3.14159265f / 180.0f, c = std::cos(a), s = std::sin(a);
            for (int row = 0; row < 3; row++) {
                const float up = mtx[row * 4 + 1], fwd = mtx[row * 4 + 2];
                mtx[row * 4 + 1] = c * up - s * fwd;
                mtx[row * 4 + 2] = s * up + c * fwd;
            }
        }

        /*
         * Surfen op een helling : de pop staat loodrecht op zijn schild. Het schild zelf komt met zijn echte stand
         * binnen (WPN, t.o.v. de echte Link) ; zit de helling al in de stand van Link, dan wijst het schild in zijn
         * kader omhoog en gebeurt hier niets. Kleine hoeken overslaan (het schild ligt nooit helemaal recht).
         */
        constexpr float BoardMinUp = 0.62f /* ~52 graden */, BoardFlatUp = 0.995f /* ~6 graden */;
        float s_BoardUp[3] = { 0.0f, 1.0f, 0.0f };

        void LeanOnBoard(float* mtx) {
            float want[3] = { 0.0f, 1.0f, 0.0f }, up[3];
            if (coop::anim_state::g_Remote.load() == coop::anim_state::Surf && coop::weapons::RemoteBoardUp(up) && up[1] >= BoardMinUp
                && up[1] < BoardFlatUp)
                std::memcpy(want, up, sizeof(want));
            float len = 0.0f;
            for (int i = 0; i < 3; i++) {
                s_BoardUp[i] += (want[i] - s_BoardUp[i]) * 0.25f;
                len += s_BoardUp[i] * s_BoardUp[i];
            }
            len = std::sqrt(len);
            for (float& v : s_BoardUp)
                v /= len;
            const float x = s_BoardUp[0], y = s_BoardUp[1], z = s_BoardUp[2];
            if (y > 0.9999f)
                return;
            static int s_LeanLogs = 0;
            if (s_Frames % 30 == 0 && s_LeanLogs++ < 60)
                Logging.Log("[botw-coop] externe acteur : surft, pop helt %.0f graden mee met het schild (zij %.2f, voor %.2f)",
                    static_cast<double>(std::acos(y) * 180.0f / 3.14159265f), static_cast<double>(x), static_cast<double>(z));
            /* Kortste draaiing die (0, 1, 0) op (x, y, z) brengt. */
            const float k = 1.0f / (1.0f + y);
            const float r[3][3] = { { 1.0f - x * x * k, x, -x * z * k }, { -x, y, -z }, { -x * z * k, z, 1.0f - z * z * k } };
            for (int row = 0; row < 3; row++) {
                const float m[3] = { mtx[row * 4], mtx[row * 4 + 1], mtx[row * 4 + 2] };
                for (int c = 0; c < 3; c++)
                    mtx[row * 4 + c] = m[0] * r[0][c] + m[1] * r[1][c] + m[2] * r[2][c];
            }
        }

        /* Reeksnaam (vaste tekst) voor het eerst gespeeld : een totaalplafond was al op voor het surfen begon. */
        bool FirstPlayed(const char* name) {
            static const char* s_Played[1536] = {};
            for (const char*& p : s_Played) {
                if (p == nullptr) {
                    p = name;
                    return true;
                }
                if (std::strcmp(p, name) == 0)
                    return false;
            }
            return false;
        }

        std::uint32_t s_ShownFor = 0;     /* stand, hand en boog waar de lopende reeks bij hoort */
        std::uint8_t s_ToldBefore = 0;    /* stand van de partner bij het vorige beeld */
        std::uint8_t s_Carried = coop::anim_state::Carry; /* laatst gedragen : steen, bom, ton of pot */
        std::uint64_t s_ActionPlayedMs = 0, s_ActionPlayedFrame = 0; /* laatst getoonde actie van de partner */
        bool s_ActionStanding = false;    /* de lopende actie hoort bij stilstaan : stopt als de partner wegloopt */
        bool s_ActionSoft = false;        /* ook al bij langzaam lopen, en zodra hij iets anders gaat doen */
        std::uint8_t s_ActionTold = coop::anim_state::Ground; /* zijn stand toen die begon */
        bool s_OpeningGlider = false;     /* pakt de paraglider : stopt als hij er alweer mee klaar is */
        bool s_LeavingSaddle = false;     /* stapt af : de clip hangt naast het zadel tot zijn plek naar beneden gaat */
        float s_SaddleY = 0.0f;
        std::uint8_t s_CutWay = 0;        /* hoogte van de volgende slag in het zadel (puppet_pose.hpp, CutWay) */
        std::uint64_t s_CutWayUntil = 0;  /* spel-ms */
        std::uint64_t s_ClimbSince = 0;   /* spel-ms waarop hij de wand greep ; 0 : hangt niet */
        int s_Rush = 0;                   /* hoeveelste slag van de flurry rush */
        std::uint64_t s_RushMs = 0;
        const char* s_StepEnd = "StepEdB"; /* neerkomen aan de kant van de laatste zijsprong */

        /* Korte clip tussen twee houdingen (puppet_pose::Between) : hoort bij s_BetweenTo en stopt zodra hij iets anders gaat doen. */
        const char* s_Between = nullptr;
        const char* s_BetweenTo = nullptr;
        std::uint64_t s_BetweenUntil = 0, s_RanUntil = 0; /* spel-ms */

        bool LeftFootAhead(std::uintptr_t actor) {
            static coop::game::Bone s_Left, s_Right;
            float left[12], right[12];
            return !coop::game::ReadBone(actor, "Toe_L", s_Left, left) || !coop::game::ReadBone(actor, "Toe_R", s_Right, right) || left[11] >= right[11];
        }

        /* Speelt name, of fallback als het pakket van de pop die reeks nog niet heeft. */
        bool PlayOneShot(std::uintptr_t actor, const char* name, const char* fallback, int holdMs, const char* why) {
            s_ActionUntilMs = GameMs() + static_cast<std::uint64_t>(holdMs);
            s_ActionStanding = s_ActionSoft = s_LeavingSaddle = s_OpeningGlider = false;
            if (s_Fall != FallPart::None)
                SetFall(FallPart::None); /* wie valt of opstaat zet dit hierna weer aan */
            bool ok = coop::game::PlayActorSequence(actor, name);
            if (!ok && fallback != nullptr) {
                name = fallback;
                ok = coop::game::PlayActorSequence(actor, name);
            }
            s_Sequence = name;
            s_Candidate = name;
            s_SequenceRetries = 3;
            s_SequenceFrame = s_Frames;
            if (s_ActionsPlayed++ < LogAlways || FirstPlayed(name))
                Logging.Log("[botw-coop] externe acteur : actie \"%s\" (%d ms, %s)%s", name, holdMs, why, ok ? "" : " NIET GESTART");
            return true;
        }

        /* Hij is weer levend of staat op. Onwaar als er niets begint (hij stond al, of UpdateFall doet het). */
        bool StandUp(std::uintptr_t actor) {
            if (Fallen()) {
                s_FallUpAsked = true;
                return false;
            }
            if (!s_Lying)
                return false;
            const float from = CurrentTilt();
            ResetTilt();
            PlayOneShot(actor, "GetUp_F", "GetUp", static_cast<int>(GetUpHoldMs), "partner staat op");
            s_ReviveFrom = from;
            SetFall(FallPart::Reviving);
            return true;
        }

        /* Hij gaat neer. Speelt de wankel van onze eigen treffer nog maar net, dan valt hij daaruit zonder opnieuw te beginnen. */
        bool FallDown(std::uintptr_t actor, int direction) {
            const bool staggers = s_Sequence != nullptr && std::strncmp(s_Sequence, DamageBase[HeavyLevel], 7) == 0 && s_Frames - s_SequenceFrame < 15;
            if (!staggers) {
                s_LastDirection = direction;
                PlayOneShot(actor, DamageNames[HeavyLevel][direction], DamageBase[HeavyLevel], HoldMs[HeavyLevel], "partner, gaat neer");
            }
            s_FallDirection = s_LastDirection;
            s_FallUpAsked = false;
            s_FallOffFeet = 0;
            SetFall(FallPart::Falling);
            return !staggers;
        }

        /* Zolang hij valt of ligt. Waar als er een reeks begon. */
        bool UpdateFall(std::uintptr_t actor) {
            const int ms = static_cast<int>(GameMs() - s_FallSince);
            const std::uint8_t told = coop::anim_state::g_Remote.load();
            s_FallOffFeet = !s_Down && (coop::puppet_pose::OffFeet(told) || coop::puppet_pose::Riding(told)) ? s_FallOffFeet + 1 : 0;
            if (s_FallOffFeet >= 5) { /* van een rand gevallen, in het water of alweer in het zadel */
                SetFall(FallPart::None);
                s_ActionUntilMs = 0;
                return false;
            }
            if (s_Fall == FallPart::Falling) {
                if (!coop::puppet_fall::Landed(ms))
                    return false;
                PlayOneShot(actor, DownNames[s_FallDirection], nullptr, coop::puppet_fall::LieMs, "partner ligt");
                SetFall(FallPart::Down);
                return true;
            }
            if (s_Down || ms < 2 * coop::puppet_fall::MorphMs || (!s_FallUpAsked && ms < coop::puppet_fall::LieMs))
                return false;
            PlayOneShot(actor, GetUpNames[s_FallDirection], "GetUp", coop::puppet_fall::UpMs, "partner staat op");
            s_LeanFrom = {};
            s_ActionStanding = true; /* loopt hij alweer, dan niet liggend meeschuiven */
            return true;
        }

        const char* RideHit() { return coop::anim_state::g_Remote.load() == coop::anim_state::Horse ? "RideHit" : "BikeHit"; }

        /* Actie van de partner (ACT) tonen ; onwaar als er niets te tonen valt. */
        bool PlayAction(std::uintptr_t actor, std::uint8_t code, std::uint64_t nowMs) {
            using coop::anim_state::ActionKind;
            if (code >= coop::anim_state::ActRideAim && code <= coop::anim_state::ActRideAimLast) {
                s_CutWay = static_cast<std::uint8_t>(code - coop::anim_state::ActRideAim + 1);
                s_CutWayUntil = GameMs() + 3500; /* normaal komt de slag in hetzelfde bericht ; bij een proef 2,5 s later */
                return false;
            }
            if (code == coop::anim_state::ActWarpIn) {
                s_Look.Landed(nowMs);
                return false;
            }
            if (code == coop::anim_state::ActWarpOut) {
                if (!IsPuppet())
                    return false;
                s_Look.Leave(actor, nowMs, coop::warp_look::OutMs);
                /* Staat hij gewoon, dan ook de houding van het spel. In de lucht, aan een wand of rijdend alleen het licht. */
                return s_Look.Out() && !s_Down && coop::anim_state::g_Remote.load() == coop::anim_state::Ground
                    && PlayOneShot(actor, "Warp", nullptr, static_cast<int>(coop::warp_look::OutMs), "partner teleporteert");
            }
            int holdMs = 0;
            const char* a = coop::anim_state::ActionSequence(code, holdMs);
            if (a != nullptr && IsPuppet() && std::strcmp(a, "Warp") == 0) {
                s_Look.Leave(actor, nowMs, coop::warp_look::MapOutMs); /* kaartreis van het spel zelf ; daarna laadt hij */
                holdMs = 20000; /* tot hij weg is : opgelost blijft hij zo staan */
            }
            if (code == coop::anim_state::ActShock)
                coop::puppet_look::Receive(coop::puppet_look::Shock, 700);
            const bool light = code == coop::anim_state::ActHitUpper || code == coop::anim_state::ActHitSneak;
            const bool damage = light || (code >= ActDamageS && code <= ActDamageL);
            if (a != nullptr && IsPuppet() && code == ActDead) {
                /* Dood : Nml_Die en DamageL zagen er bij de pop vreemd uit (traag ineenzakken, opgerold ; speltest
                   21-12-2026). De pop wankelt zoals bij een zware klap ; zolang de partner dood is (tot opstaan of
                   DeadDownMs) reageert hij niet op nieuwe klappen. */
                s_Down = true;
                s_DownAtMs = nowMs;
                s_GetUpAtMs = nowMs + DeadDownMs;
                if (Fallen())
                    return false; /* de klap was dodelijk : hij blijft liggen */
                /* Echt neervallen (gebruiker 21-12-2026 : "ging hij niet doodvallen of weer omhoog staan") : Nml_Die en de
                   mod kantelt de pop mee (twee stappen, zie TiltDead) ; hij blijft liggen tot hij weer leeft en staat
                   dan op met Nml_Damage_L_F_Standup. Nml_Damage_L_F eindigde als een bolletje (gefilmd 21-12-2026). */
                s_Lying = true;
                StartTilt(TiltLying, DieTiltDelayMs, DieTiltMs, CurrentTilt());
                s_Tilt2To = TiltDead;
                s_Tilt2StartMs = s_Frames * 1000 / 30 + DeadTilt2DelayMs;
                s_Tilt2Ms = DeadTilt2Ms;
                return PlayOneShot(actor, "Dead", "DamageL", static_cast<int>(DeadDownMs) + 2000, "partner dood");
            }
            if (a != nullptr && IsPuppet() && code == coop::anim_state::ActRideDead) {
                /* Dood op het paard : eigen clip, hij zakt opzij in het zadel. Verder als hierboven, zonder kantelen. */
                s_Down = true;
                s_DownAtMs = nowMs;
                s_GetUpAtMs = nowMs + DeadDownMs;
                return PlayOneShot(actor, a, "DamageM", static_cast<int>(DeadDownMs), "partner dood te paard");
            }
            /* ACT 17 (hij ving onze klap op) alleen overslaan als wij dat al voorspeld hadden ; anders toch tonen. */
            if (a != nullptr && IsPuppet() && (damage || (code == coop::anim_state::ActGuardHit && s_PredictedGuard))
                && ((nowMs < s_OwnReactionUntilMs && code != ActDamageL) || s_Down || Fallen()))
                a = nullptr; /* zelfde treffer al gespeeld (PredictHitReaction), of dood */
            else if (a != nullptr && IsPuppet() && code == ActGetUp) {
                s_GetUpAtMs = 0; /* weer levend */
                if (s_Down)
                    s_Look.Heal(actor, nowMs);
                s_Down = false;
                return StandUp(actor);
            } else if (a != nullptr && IsPuppet() && damage && coop::puppet_look::InWater(coop::anim_state::g_Remote.load())) {
                return PlayOneShot(actor, "SwimHit", nullptr, 600, "partner, in het water");
            } else if (a != nullptr && IsPuppet() && (light || code == ActDamageS) && coop::puppet_pose::Riding(coop::anim_state::g_Remote.load())) {
                return PlayOneShot(actor, RideHit(), nullptr, holdMs, "partner, rijdend"); /* hij blijft zitten */
            } else if (a != nullptr && IsPuppet() && code == coop::anim_state::ActHitUpper && GameMs() < s_ActionUntilMs && s_Sequence != nullptr
                       && std::strncmp(s_Sequence, DamageBase[0], 6) == 0) {
                a = nullptr; /* zelfde klap : het hele lijf wankelt al */
            } else if (a != nullptr && IsPuppet() && damage && !light) {
                const int level = code - ActDamageS == 2 ? HeavyLevel : code - ActDamageS;
                /* Echt neer (ACT 14), ook als wij de wankel al voorspeld hadden. Rijdend of in de lucht blijft het bij de wankel. */
                if (const std::uint8_t told = coop::anim_state::g_Remote.load(); code == ActDamageL && !coop::puppet_pose::OffFeet(told)
                    && !coop::puppet_pose::Riding(told))
                    return FallDown(actor, DirectionFromLocal());
                if (nowMs < s_OwnReactionUntilMs)
                    return false;
                s_LastDirection = DirectionFromLocal();
                return PlayOneShot(actor, DamageNames[level][s_LastDirection], DamageBase[level], HoldMs[level], "partner");
            }
            if (a != nullptr && IsPuppet() && code == coop::anim_state::ActStep) {
                /* Zijsprong : links, rechts of achteruit volgens de beweging t.o.v. zijn kijkrichting (as 0 = links,
                   zie HitDirection). Geen meting : achteruit als standaard. */
                coop::session::Sample sp, sl;
                std::uint64_t su = 0;
                float flat = 0.0f, vy = 0.0f, dx = 0.0f, dz = 0.0f;
                a = "StepB";
                if (coop::session::g_Remote.Snapshot(sp, sl, su) && RemoteVelocity(flat, vy, &dx, &dz) && flat > 0.5f) {
                    const float f = dx * sl.m_Mtx[2] + dz * sl.m_Mtx[10];
                    const float l = dx * sl.m_Mtx[0] + dz * sl.m_Mtx[8];
                    a = std::fabs(l) > std::fabs(f) ? (l > 0.0f ? "StepL" : "StepR") : "StepB";
                }
                s_StepEnd = a[4] == 'L' ? "StepEdL" : a[4] == 'R' ? "StepEdR" : "StepEdB";
            }
            if (float flat = 0.0f, vy = 0.0f, dx = 0.0f, dz = 0.0f; a != nullptr && IsPuppet() && code == coop::anim_state::ActClimbJump
                && RemoteVelocity(flat, vy, &dx, &dz) && flat > 0.5f) {
                /* Klimsprong opzij of schuin in plaats van omhoog. */
                coop::session::Sample sp, sl;
                std::uint64_t su = 0;
                if (coop::session::g_Remote.Snapshot(sp, sl, su)) {
                    const float len = std::sqrt(dx * dx + dz * dz), side = (dx * sl.m_Mtx[0] + dz * sl.m_Mtx[8]) / len * flat;
                    if (const char* const way = coop::puppet_pose::ClimbWay(side, std::fabs(vy)); *way != '\0')
                        a = Intern({ "ClimbJump", way });
                }
            }
            if (float flat = 0.0f, vy = 0.0f, dx = 0.0f, dz = 0.0f; a != nullptr && IsPuppet()
                && (code == coop::anim_state::ActRoll || code == coop::anim_state::ActJump) && RemoteVelocity(flat, vy, &dx, &dz)) {
                if (code == coop::anim_state::ActJump) {
                    if (flat < coop::puppet_pose::Still)
                        a = "JumpUp"; /* uit stand */
                } else if (coop::session::Sample sp, sl; flat > 0.5f) {
                    std::uint64_t su = 0;
                    if (coop::session::g_Remote.Snapshot(sp, sl, su)) {
                        const float f = dx * sl.m_Mtx[2] + dz * sl.m_Mtx[10], l = dx * sl.m_Mtx[0] + dz * sl.m_Mtx[8];
                        a = std::fabs(l) > std::fabs(f) ? (l > 0.0f ? "RollL" : "RollR") : f < 0.0f ? "RollB" : "Roll";
                    }
                }
            }
            if (float flat = 0.0f, vy = 0.0f; a != nullptr && code == coop::anim_state::ActGlideOn && RemoteVelocity(flat, vy) && vy < -15.0f)
                a = "GlideOnF"; /* snelle val : het spel kiest hem vanaf 18 m/s, onze meting loopt iets achter */
            if (a == nullptr || !IsPuppet())
                return false;
            const std::uint8_t told = coop::anim_state::g_Remote.load();
            const std::uint8_t melee = coop::anim_state::g_RemoteMelee.load(std::memory_order_relaxed);
            float flat = 0.0f, vy = 0.0f;
            const bool measured = RemoteVelocity(flat, vy);
            if (code == coop::anim_state::ActBowCharge || code == coop::anim_state::ActBowShoot) {
                /* Boog : het bovenlijf spant of schiet, de benen (of het paard) gaan door. Geen eigen clip van het hele lijf :
                   die liet de partner twee seconden schuiven als hij met gespannen boog liep. */
                const bool shot = code == coop::anim_state::ActBowShoot;
                s_ShotUntil = shot ? GameMs() + 330 : 0;
                s_DrawUntil = GameMs() + (shot ? 600 : 400);
                const char* const seq = WantedSequence();
                PlayOneShot(actor, seq, nullptr, 0, shot ? "partner schiet" : "partner spant de boog");
                return true;
            }
            if (code == coop::anim_state::ActReload) {
                s_LoadUntil = GameMs() + static_cast<std::uint64_t>(holdMs);
                s_ShotUntil = 0;
                return false; /* de keuze hieronder laat het zien, met lopende benen */
            }
            const ActionKind kind = coop::anim_state::KindOfAction(code);
            if (kind == ActionKind::ByState)
                return false;
            coop::puppet_pose::Input hands; /* wapen of steen in zijn handen : die blijven staan als zijn benen springen */
            hands.m_State = told;
            hands.m_Hold = coop::anim_state::g_RemoteHold.load(std::memory_order_relaxed);
            const char* const drawn = coop::puppet_pose::HoldTail(hands.m_Hold);
            const bool carries = *coop::puppet_pose::CarryTail(told) != '\0';
            if (code == coop::anim_state::ActLand && told == coop::anim_state::Ground && measured && flat >= coop::puppet_pose::WalkMax)
                return PlayOneShot(actor, Intern({ "LandRun", drawn }), "Land", 270, "partner"); /* rent door */
            if (carries && (code == coop::anim_state::ActStair || code == coop::anim_state::ActBrake || code == coop::anim_state::ActTurn))
                return false; /* de houding zelf laat genoeg zien */
            const bool off = coop::puppet_pose::StepsOff(code);
            if (off || coop::puppet_pose::StepsOn(code) || code == coop::anim_state::ActRideJump) {
                /* Op- en afstappen en eraf springen : zijn stand (rijden of niet) kan net voor of na de actie binnenkomen. */
            } else if (code == coop::anim_state::ActBikeJump) {
                if (told == coop::anim_state::Horse)
                    a = "RideJump"; /* module van voor nl.7.12 : meldt van een paard springen zo */
            } else if (code == coop::anim_state::ActRideCutJump) {
                /* Springt met een slag van het zadel : hij rijdt al niet meer. */
            } else if (coop::puppet_pose::Riding(told)) {
                /* Te paard of op de motor : alleen wat rijdend kan, geen staande aanval of sprong. */
                const bool horse = told == coop::anim_state::Horse;
                const auto held = coop::anim_state::g_RemoteHeld.load(std::memory_order_relaxed);
                if (kind == ActionKind::RideCut) {
                    const auto way = static_cast<coop::puppet_pose::CutWay>(GameMs() < s_CutWayUntil ? s_CutWay : 0);
                    s_CutWayUntil = 0;
                    a = Intern(coop::puppet_pose::RideCut(horse, code == coop::anim_state::ActRideCutLeft, melee, way));
                    if (melee == coop::anim_state::HoldLsword)
                        holdMs = 1100; /* die clips zijn langer */
                } else if (code == coop::anim_state::ActToss)
                    return PlayOneShot(actor, Intern({ horse ? "HorseToss" : "BikeToss", coop::puppet_pose::MeleeTail(melee) }), nullptr, holdMs, "partner, rijdend");
                else if (code == coop::anim_state::ActEquipOn || code == coop::anim_state::ActEquipOff)
                    return PlayOneShot(actor, Intern({ horse ? "Horse" : "Bike", code == coop::anim_state::ActEquipOn ? "EquipOn" : "EquipOff",
                        held == coop::anim_state::HoldNone ? "_S" : coop::puppet_pose::HoldTail(held) }), nullptr, holdMs, "partner, rijdend");
                else if (code == coop::anim_state::ActRideReady)
                    a = horse ? "RideReady" : "BikeReady";
                else if (std::strncmp(a, horse ? "Horse" : "Bike", horse ? 5 : 4) != 0)
                    return false;
            } else if (code == coop::anim_state::ActRideReady || std::strncmp(a, "Horse", 5) == 0 || std::strncmp(a, "Bike", 4) == 0) {
                return false; /* hij is er intussen af */
            }
            if (code == coop::anim_state::ActStepLand)
                a = s_StepEnd;
            else if ((code == coop::anim_state::ActBrake || code == coop::anim_state::ActTurn) && measured) {
                if (flat < coop::puppet_pose::WalkMax)
                    return false; /* uit een wandeling : gewoon stilstaan */
                if (code == coop::anim_state::ActBrake && flat >= coop::puppet_pose::RunMax) {
                    a = "BrakeDash";
                    holdMs = 550;
                }
            }
            if (code == coop::anim_state::ActJump) {
                hands.m_Burning = coop::weapons::RemoteWeaponBurns();
                a = Intern({ a, coop::puppet_pose::AirTail(hands) });
            } else if (code == coop::anim_state::ActLand && carries) {
                a = Intern({ a, coop::puppet_pose::CarryTail(told) });
            } else if (code == coop::anim_state::ActLand || code == coop::anim_state::ActStair || code == coop::anim_state::ActBrake || code == coop::anim_state::ActTurn
                       || code == coop::anim_state::ActRideJump || code == coop::anim_state::ActBikeJump) {
                a = Intern({ a, drawn });
            } else if (code == coop::anim_state::ActUnfreeze && s_FrozeLow) {
                a = "SneakThaw";
            } else if (code == coop::anim_state::ActClimbSlip && (s_ClimbSince == 0 || GameMs() - s_ClimbSince < 400)) {
                /* Komt net aan de wand : dan is het geen uitglijden, hij grijpt zich vast (Player_ClimbSlip.bas kiest op de vorige reeks). */
                a = measured && vy < -12.0f ? "WallGrabFast" : "WallGrab";
                holdMs = 600;
            }
            if (code == coop::anim_state::ActRush) {
                s_Rush = GameMs() - s_RushMs < 1500 ? s_Rush + 1 : 1;
                s_RushMs = GameMs();
            }
            switch (kind) {
                case ActionKind::Soft:
                    if (measured && flat > 1.0f)
                        return false;
                    break;
                case ActionKind::Upper:
                case ActionKind::UpperMelee:
                case ActionKind::UpperHeld: {
                    /* Lopend blijven de benen lopen. Gehurkt, zwemmend, klimmend... : de stand zelf laat genoeg zien. */
                    const bool free = told == coop::anim_state::Ground || told == coop::anim_state::Lock || told == coop::anim_state::Guard
                        || told == coop::anim_state::Aim || told == coop::anim_state::ThrowAim || told == coop::anim_state::RuneReady
                        || told == coop::anim_state::Carry || told == coop::anim_state::CarryBomb;
                    if (!free)
                        return false;
                    const auto held = coop::anim_state::g_RemoteHeld.load(std::memory_order_relaxed);
                    a = Intern({ a, kind == ActionKind::Upper ? "" : kind == ActionKind::UpperMelee ? coop::puppet_pose::MeleeTail(melee)
                        : held == coop::anim_state::HoldNone ? "_S" : coop::puppet_pose::HoldTail(held), coop::puppet_pose::PlainLegs(flat) });
                    break;
                }
                case ActionKind::Whole:
                case ActionKind::Standing:
                    if (code == coop::anim_state::ActRush)
                        a = Intern(coop::puppet_pose::RushPose(s_Rush, melee));
                    else if (const char* const tail = coop::puppet_pose::CutTail(a, melee); *tail != '\0') {
                        a = Intern({ a, tail });
                        if (std::strcmp(a, "CutJustEnd_L") == 0)
                            holdMs = 1500; /* zijn klap valt pas na 0,7 s */
                    }
                    break;
                default:
                    break;
            }
            if (code == coop::anim_state::ActThrow || code == coop::anim_state::ActPutDown) {
                const bool thrown = code == coop::anim_state::ActThrow, bomb = s_Carried == coop::anim_state::CarryBomb;
                const char* const what = bomb ? "Bomb" : s_Carried == coop::anim_state::CarryBarrel ? "Barrel"
                    : s_Carried == coop::anim_state::CarryPot ? "Pot" : "";
                a = Intern({ a, what });
                if (bomb)
                    holdMs = thrown ? 800 : 500;
            }
            PlayOneShot(actor, a, nullptr, holdMs, "partner");
            s_ActionStanding = kind == ActionKind::Standing || kind == ActionKind::Soft;
            s_ActionSoft = kind == ActionKind::Soft;
            s_ActionTold = told;
            s_LeavingSaddle = off && s_HasWritten;
            s_OpeningGlider = code == coop::anim_state::ActGlideOn;
            s_SaddleY = s_LastWritten[1];
            return true;
        }

        /* Nieuwe pop : oude acties, treffers en houdingen niet nog eens afspelen (anders speelde een oude ACT 15 de dood
           opnieuw ; review 21-12-2026). */
        void ForgetMoves() {
            s_ActionSeen = coop::anim_state::g_RemoteActions.load(std::memory_order_acquire);
            s_HitSeen = s_HitReq.load(std::memory_order_acquire);
            s_ActionUntilMs = s_GetUpAtMs = s_ShotUntil = s_DrawUntil = s_LoadUntil = s_RanUntil = 0;
            s_Down = s_ActionStanding = s_ActionSoft = s_LeavingSaddle = s_OpeningGlider = s_FrozeLow = false;
            s_CutWayUntil = s_ClimbSince = 0;
            s_Look.Forget();
            s_Between = s_BetweenTo = nullptr;
            s_ToldBefore = coop::anim_state::g_Remote.load();
            s_LastMove = {};
            s_Lean = s_Slope = s_Curve = s_Rise = s_Aim = s_Pitch = 0;
            ResetTilt();
        }

        /* Hoe ver hij is opgelost, ook op zijn kleren en wat hij draagt. */
        void ApplyLook() {
            float level = 0.0f;
            const bool busy = s_Look.Step(s_Actor, coop::clock::NowMs(), level);
            /* Hij verschijnt weer : dan staat hij niet meer in de houding van zijn vertrek (die wacht anders tot 20 s op het laden). */
            if (s_LookOut && !s_Look.Out() && s_Sequence != nullptr && std::strcmp(s_Sequence, "Warp") == 0) {
                s_ActionUntilMs = 0;
                static int s_Logs = 0;
                if (s_Logs++ < 20)
                    Logging.Log("[botw-coop] teleportbeeld : aangekomen, houding van het vertrek klaar");
            }
            s_LookOut = s_Look.Out();
            if (!busy)
                return;
            coop::gear::SetDissolve(level);
            coop::weapons::SetDissolve(level);
        }

        /* true si une sequence a ete (re)lancee a cette image. */
        bool UpdateSequence(std::uintptr_t actor) {
            const std::uint64_t nowMs = coop::clock::NowMs();
            if (const std::uint32_t req = s_HitReq.load(std::memory_order_acquire); req != s_HitSeen) {
                s_HitSeen = req;
                coop::session::Sample prev, last;
                std::uint64_t updates = 0;
                if (IsPuppet() && !s_Down && !Fallen() && coop::session::g_Remote.Snapshot(prev, last, updates)) {
                    int level = s_HitLevel.load(std::memory_order_relaxed);
                    level = level < 0 ? 0 : level > 2 ? 2 : level;
                    const float from[3] = { s_HitFrom[0].load(), s_HitFrom[1].load(), s_HitFrom[2].load() };
                    const int dir = HitDirection(last.m_Mtx, from);
                    s_LastDirection = dir;
                    /* Partner met schild omhoog, wij voor hem : hij vangt de klap op (zijn kant doet geen schade, pvp.cpp). */
                    /* Zelfde regel als pvp.cpp BlockedByShield : binnen ~85 graden van zijn voorkant. Zwaar (bom) niet. */
                    const float gx = from[0] - last.m_Mtx[3], gz = from[2] - last.m_Mtx[11];
                    const float gl = std::sqrt(gx * gx + gz * gz), fl = std::sqrt(last.m_Mtx[2] * last.m_Mtx[2] + last.m_Mtx[10] * last.m_Mtx[10]);
                    const bool front = gl < 0.05f || fl < 0.05f || (gx * last.m_Mtx[2] + gz * last.m_Mtx[10]) / (gl * fl) > 0.08f;
                    s_PredictedGuard = false;
                    if (front && level < 2 && coop::anim_state::g_Remote.load() == coop::anim_state::Guard) {
                        s_PredictedGuard = true;
                        s_OwnReactionUntilMs = nowMs + 800;
                        return PlayOneShot(actor, "GuardHit", "GuardJust", 500, "onze klap op zijn schild");
                    }
                    /* Aan een wand, in het water of in de lucht : geen staande wankel ; wat hij echt doet meldt hij zelf. */
                    const std::uint8_t told = coop::anim_state::g_Remote.load();
                    if (coop::puppet_pose::OffFeet(told))
                        return false;
                    const int window = s_HitWindowMs.load(std::memory_order_relaxed);
                    s_OwnReactionUntilMs = nowMs + (window > 0 ? window : level == 2 ? 3500 : 1500);
                    const int shown = level == 2 ? HeavyLevel : level;
                    /* Meerdere pijlen van een boog (2 of 3 tegelijk) of een bom met een pijl : binnen 350 ms de clip
                       niet opnieuw starten, dat hakte (speltest 21-12-2026, Weapon_Bow_032 : drie keer DamageS in 100 ms). */
                    if (nowMs - s_LastOwnHitMs < 350 && shown <= s_LastOwnHitShown)
                        return false;
                    s_LastOwnHitMs = nowMs;
                    s_LastOwnHitShown = shown;
                    if (level < 2 && coop::puppet_pose::Riding(told))
                        return PlayOneShot(actor, RideHit(), nullptr, 560, "onze treffer, rijdend");
                    return PlayOneShot(actor, DamageNames[shown][dir], DamageBase[shown], HoldMs[shown], level == 2 ? "onze treffer, zwaar" : "onze treffer");
                }
            }
            /* Fee of opnieuw tot leven zonder ACT 16 (review 21-12-2026) : weer levens, dan niet 8 s blijven negeren. */
            if (s_Down && nowMs >= s_DownAtMs + 1500 && coop::status::g_RemoteLife.load() > 0)
                s_GetUpAtMs = nowMs;
            if (s_Down && s_GetUpAtMs != 0 && nowMs >= s_GetUpAtMs
                && coop::puppet_fall::StaysDead(coop::status::g_RemoteLife.load(), nowMs - s_DownAtMs)) {
                /* Nog steeds dood : anders stond hij na 8 s op en bleef het genezende licht weg als hij daarna pas gered werd. */
                s_GetUpAtMs = nowMs + 500;
                if (s_ActionUntilMs < GameMs() + 1500)
                    s_ActionUntilMs = GameMs() + 1500;
            }
            if (s_GetUpAtMs != 0 && nowMs >= s_GetUpAtMs) {
                s_GetUpAtMs = 0; /* weer levend */
                if (s_Down && coop::status::g_RemoteLife.load() > 0)
                    s_Look.Heal(actor, nowMs);
                s_Down = false;
                if (!s_Lying && !Fallen())
                    s_ActionUntilMs = 0; /* dood te paard : niets om uit op te staan */
                if (IsPuppet() && StandUp(actor))
                    return true;
            }
            const std::uint8_t toldNow = coop::anim_state::g_Remote.load(), toldBefore = s_ToldBefore;
            s_ToldBefore = toldNow;
            const bool climbs = toldNow == coop::anim_state::Climb || toldNow == coop::anim_state::ClimbWait;
            s_ClimbSince = !climbs ? 0 : s_ClimbSince == 0 ? GameMs() + 1 : s_ClimbSince;
            if (toldNow == coop::anim_state::Frozen && toldBefore != toldNow)
                s_FrozeLow = toldBefore == coop::anim_state::Sneak || toldBefore == coop::anim_state::SneakAim;
            else if (toldNow != coop::anim_state::Frozen && toldNow != toldBefore && toldBefore != coop::anim_state::Frozen)
                s_FrozeLow = false;
            if (toldBefore == coop::anim_state::Glide && climbs && IsPuppet() && !s_Down)
                return PlayOneShot(actor, "WallDash", nullptr, 300, "partner grijpt de wand uit de lucht"); /* Player_ClimbMove.bas na ParashawlGlide */
            if (toldBefore == coop::anim_state::SitFire && toldNow == coop::anim_state::Ground && IsPuppet() && !s_Down) {
                PlayOneShot(actor, "SitEnd", nullptr, 1000, "partner staat op van het vuur");
                s_ActionStanding = true;
                return true;
            }
            const auto lifts = [](std::uint8_t c) {
                return c == coop::anim_state::Carry || c == coop::anim_state::CarryBomb || c == coop::anim_state::CarryBarrel || c == coop::anim_state::CarryPot;
            };
            if (lifts(toldNow)) {
                s_Carried = toldNow;
                /* Dat het een ton of pot is meldt hij pas als die van de grond is : dan niet nog eens optillen, wel zo dragen. */
                const bool bomb = toldNow == coop::anim_state::CarryBomb;
                if (IsPuppet() && !s_Down && (!lifts(toldBefore) || (bomb && toldNow != toldBefore))) {
                    const bool barrel = toldNow == coop::anim_state::CarryBarrel;
                    const bool pot = toldNow == coop::anim_state::CarryPot;
                    return PlayOneShot(actor, bomb ? "LiftUpBomb" : barrel ? "LiftUpBarrel" : pot ? "LiftUpPot" : "LiftUp", nullptr,
                        bomb || pot ? 430 : 1000, "partner tilt iets op");
                }
            }
            /* Acties een voor een : een boogtrek en het schot, of twee slagen, komen vaak in een bericht binnen. */
            const auto actions = coop::anim_state::g_RemoteActions.load(std::memory_order_acquire);
            s_ActionSeen = coop::anim_state::FirstUnread(s_ActionSeen, actions, coop::anim_state::ActionRing - 2);
            /* Van het zadel naar de grond : zijn plek zakt in een beeld ruim een halve meter. Tot dan blijft de clip staan en wacht
               de volgende actie (de landing), anders stond hij even rechtop in de lucht naast het paard. */
            if (s_LeavingSaddle && (GameMs() >= s_ActionUntilMs || s_LastWritten[1] < s_SaddleY - 0.5f)) {
                s_LeavingSaddle = false;
                s_ActionUntilMs = 0;
            }
            while (s_ActionSeen != actions) {
                const std::uint8_t code = coop::anim_state::g_RemoteRing[s_ActionSeen % coop::anim_state::ActionRing].load(std::memory_order_relaxed);
                const bool late = actions - s_ActionSeen > 4 && !coop::puppet_pose::Urgent(code);
                if (!late && (!coop::puppet_pose::NextActionReady(code, nowMs - s_ActionPlayedMs, s_Frames - s_ActionPlayedFrame)
                        || (s_LeavingSaddle && !coop::puppet_pose::Urgent(code))))
                    break;
                s_ActionSeen++;
                if (late || !PlayAction(actor, code, nowMs))
                    continue;
                s_ActionPlayedMs = nowMs;
                s_ActionPlayedFrame = s_Frames;
                return true;
            }
            if (Fallen()) {
                if (UpdateFall(actor))
                    return true;
                if (Fallen())
                    return false;
            }
            if (float flat = 0.0f, vy = 0.0f; s_ActionStanding && s_Frames - s_SequenceFrame > 15 && RemoteVelocity(flat, vy)
                && flat > (s_ActionSoft ? 0.8f : 2.0f))
                s_ActionUntilMs = 0; /* hij loopt alweer : niet kokend of tillend blijven schuiven */
            if (s_ActionSoft && toldNow != s_ActionTold && (toldNow != coop::anim_state::Ground || s_ActionTold == coop::anim_state::Sneak))
                s_ActionUntilMs = 0; /* gapen stopt zodra hij hurkt, richt of zijn schild pakt */
            if (s_OpeningGlider && toldNow != coop::anim_state::Glide && s_Frames - s_SequenceFrame > 8)
                s_ActionUntilMs = 0; /* meteen weer dicht of geland */
            /* Meetregel : een naam die niet in zijn pakket staat start zonder fout ; vijf beelden later draait er dan nog iets anders. */
            if (s_Sequence != nullptr && s_SequenceRetries > 0 && s_Frames - s_SequenceFrame == 5 && IsPuppet())
                if (const char* const runs = coop::anim_state::RunningOn(actor); *runs != '\0' && std::strcmp(runs, s_Sequence) != 0)
                    coop::anim_state::NotePartnerMissing(s_Sequence);
            if (s_Sequence != nullptr && s_Frames - s_SequenceFrame == 5 && coop::puppet_pose::OneWay(s_Sequence)
                && std::strcmp(coop::anim_state::RunningOn(actor), s_Sequence) == 0)
                s_SequenceRetries = 3; /* loopt : niet nog eens gaan zitten */
            if (GameMs() < s_ActionUntilMs)
                return false; /* l'action se termine avant de reprendre l'allure */
            const char* want = WantedSequence();
            if (s_Sequence != nullptr && coop::puppet_pose::Runs(s_Sequence))
                s_RanUntil = GameMs() + 300;
            if (s_Between != nullptr) {
                if (want == s_BetweenTo && s_Sequence == s_Between && GameMs() < s_BetweenUntil)
                    return false;
                s_Between = nullptr;
            }
            /* Keuze op snelheid : 3 beelden vasthouden (geen geflikker). Een nieuwe stand of een ander ding in de hand meteen
               tonen ; zweven en vallen 1 beeld later, die wisselen elkaar soms kort af. */
            const std::uint8_t told = coop::anim_state::g_Remote.load();
            const std::uint32_t meant = told | coop::anim_state::g_RemoteHold.load(std::memory_order_relaxed) << 8
                | (GameMs() < s_ShotUntil ? 1u << 16 : 0u) | (GameMs() < s_DrawUntil ? 1u << 17 : 0u)
                | (GameMs() < s_LoadUntil ? 1u << 18 : 0u);
            const int needed = meant == s_ShownFor ? 3 : told == coop::anim_state::Glide || told == coop::anim_state::Fall ? 2 : 1;
            if (want != s_Candidate) {
                s_Candidate = want;
                s_CandidateFrames = 0;
            }
            if (++s_CandidateFrames < needed && s_Sequence != nullptr)
                return false;
            s_ShownFor = meant;
            /* Un acteur tout juste cree peut ignorer l'appel : on le refait 3 fois, 1 fois par seconde
               (meme precaution que botw-coop). */
            const bool retry = want == s_Sequence && s_SequenceRetries < 3 && s_Frames - s_SequenceFrame >= 30;
            if (want == s_Sequence && !retry)
                return false;
            if (want != s_Sequence && s_Sequence != nullptr && IsPuppet())
                if (const auto pose = coop::puppet_pose::Between(s_Sequence, want, GameMs() < s_RanUntil, LeftFootAhead(actor)); pose.m_Base != nullptr) {
                    s_BetweenTo = want;
                    s_Between = want = Intern(pose);
                    s_BetweenUntil = GameMs() + coop::puppet_pose::BetweenMs;
                }
            s_SequenceRetries = want == s_Sequence ? s_SequenceRetries + 1 : 0;
            s_SequenceFrame = s_Frames;
            if (want != s_Sequence && (s_SequenceChanges++ < LogAlways || FirstPlayed(want)))
                Logging.Log("[botw-coop] externe acteur : reeks \"%s\" (voor \"%s\")", want, s_Sequence ? s_Sequence : "-");
            s_Sequence = want;
            if (!coop::game::PlayActorSequence(actor, want))
                Logging.Log("[botw-coop] externe acteur : reeks \"%s\" niet gestart (ASList onleesbaar)", want);
            return true;
        }

        void NormalizeRow(float* row) {
            const float len = std::sqrt(row[0] * row[0] + row[1] * row[1] + row[2] * row[2]);
            if (len > 0.0001f) {
                row[0] /= len;
                row[1] /= len;
                row[2] /= len;
            }
        }

        /*
         * Matrice cible du joueur distant a l'instant present.
         * false s'il n'y a pas de joueur distant (et pas de mode test).
         */
        bool GetTarget(const coop::game::PlayerState& local, float out[12], std::uint64_t& track) {
            using coop::session::RemotePlayer;
            coop::session::Sample hist[RemotePlayer::Ring];
            std::uint64_t updates = 0;
            coop::interp::Pace pace;
            const int n = coop::session::g_Remote.History(hist, updates, &pace);
            if (n > 0) {
                const auto& newest = hist[n - 1];
                track = newest.m_Track;
                const std::uint64_t now = coop::clock::NowMs();
                s_AvgIntervalMs = s_DelayMs;
                coop::session::g_InterpDelayMs.store(s_DelayMs, std::memory_order_relaxed);
                if (n >= 2)
                    s_DelayMs = coop::interp::StepDelay(s_DelayMs, coop::interp::TargetDelay(pace));
                if (track != s_AheadTrack || s_Frames != s_AheadFrame + 1) {
                    s_Blend.Reset();
                    s_WasAhead = false;
                }
                s_AheadTrack = track;
                s_AheadFrame = s_Frames;
                /* Vooruitrekenen vanaf het m-de punt van de historie. */
                const auto ahead = [&](int m, double t, float (&pos)[3]) {
                    if (m < 3)
                        return false;
                    coop::interp::Point p[3];
                    for (int k = 0; k < 3; k++) {
                        const auto& s = hist[m - 3 + k];
                        p[k] = { { s.m_Mtx[3], s.m_Mtx[7], s.m_Mtx[11] }, s.m_TimeMs };
                    }
                    return coop::interp::Ahead(p[0], p[1], p[2], t, pace.m_IntervalMs, pos,
                        pace.m_Stamped ? coop::interp::MaxStampedPaceForAheadMs : coop::interp::MaxPaceForAheadMs);
                };
                /* Nieuwe pose na vooruitrekenen : begin op de plek die we anders hadden getoond. */
                const auto finish = [&](bool isAhead, double t) {
                    float pos[3] = { out[3], out[7], out[11] };
                    if (s_WasAhead && updates != s_AheadUpdates) {
                        const std::uint64_t fresh = updates - s_AheadUpdates;
                        float shown[3];
                        if (fresh < static_cast<std::uint64_t>(n) && ahead(n - static_cast<int>(fresh), t, shown))
                            s_Blend.Start(shown, pos);
                    }
                    s_Blend.Apply(pos);
                    out[3] = pos[0];
                    out[7] = pos[1];
                    out[11] = pos[2];
                    s_WasAhead = isAhead;
                    s_AheadUpdates = updates;
                };
                const double render = s_ShowMs - static_cast<double>(s_DelayMs);
                const auto at = [](const coop::session::Sample& s) { return static_cast<double>(s.m_TimeMs); };

                if (n < 2 || now - newest.m_TimeMs >= StaleAfterMs || render >= at(newest)) {
                    /* De gegevens zijn op : kort en voorzichtig vooruitrekenen, anders stilhouden. */
                    std::memcpy(out, newest.m_Mtx, sizeof(float) * 12);
                    float pos[3];
                    const bool isAhead = now - newest.m_TimeMs < StaleAfterMs && ahead(n, render, pos);
                    if (isAhead) {
                        out[3] = pos[0];
                        out[7] = pos[1];
                        out[11] = pos[2];
                        s_Ahead++;
                    } else {
                        s_Held++;
                    }
                    finish(isAhead, render);
                    return true;
                }

                /* Les deux poses qui encadrent l'instant affiche. */
                int i = n - 2;
                while (i > 0 && at(hist[i]) > render)
                    i--;
                const auto& a = hist[i];
                const auto& b = hist[i + 1];
                float t = 0.0f;
                if (render > at(a) && b.m_TimeMs > a.m_TimeMs)
                    t = static_cast<float>(render - at(a)) / static_cast<float>(b.m_TimeMs - a.m_TimeMs);
                const float move[3] = { b.m_Mtx[3] - a.m_Mtx[3], b.m_Mtx[7] - a.m_Mtx[7], b.m_Mtx[11] - a.m_Mtx[11] };
                if (t > 1.0f || coop::interp::Jumped(std::hypot(move[0], move[1], move[2]), b.m_TimeMs - a.m_TimeMs))
                    t = 1.0f;

                for (int k = 0; k < 12; k++)
                    out[k] = a.m_Mtx[k] + (b.m_Mtx[k] - a.m_Mtx[k]) * t;
                /* Les 3 premieres colonnes de chaque ligne forment la rotation : on
                   renormalise apres le melange lineaire. */
                NormalizeRow(out + 0);
                NormalizeRow(out + 4);
                NormalizeRow(out + 8);
                s_Interpolated++;
                finish(false, render);
                return true;
            }

#ifdef COOP_TEST_SPAWN
            /* Mode test sans relais : un point fixe, a 3 m de l'endroit ou le joueur local
               est entre en jeu, sans rotation. */
            static float s_TestPos[3];
            static bool s_TestPosSet = false;
            if (!s_TestPosSet) {
                s_TestPosSet = true;
                s_TestPos[0] = local.m_Pos[0] + 3.0f;
                s_TestPos[1] = local.m_Pos[1];
                s_TestPos[2] = local.m_Pos[2];
            }
            const float identity[12] = { 1, 0, 0, 0,  0, 1, 0, 0,  0, 0, 1, 0 };
            std::memcpy(out, identity, sizeof(identity));
            out[3] = s_TestPos[0];
            out[7] = s_TestPos[1];
            out[11] = s_TestPos[2];
#ifdef COOP_TEST_CIRCLE
            /* Essai de deplacement : cercle de 4 m autour du point fixe, un tour en ~19 s. */
            const float a = static_cast<float>(s_Frames % 565) * (6.2831853f / 565.0f);
            out[3] = s_TestPos[0] + 4.0f * std::cos(a);
            out[11] = s_TestPos[2] + 4.0f * std::sin(a);
#endif
            return true;
#else
            (void)local;
            return false;
#endif
        }

    }

    void OnFrame() {
        s_Frames++;
        s_ShowMs = s_Clock.Step(static_cast<double>(coop::clock::NowUs()) / 1000.0);

        coop::game::PlayerState local;
        const bool inGame = coop::game::ReadPlayer(local) && local.m_PlayerActor != 0
            && (local.m_Pos[0] != 0.0f || local.m_Pos[1] != 0.0f || local.m_Pos[2] != 0.0f);

        if (!inGame) {
            if (s_State == State::Requested || s_UpgradeFrame != 0)
                coop::game::CancelActorRequest(s_Handle);
            s_UpgradeFrame = 0;
            coop::champion_fx::ClearRemote();
            /* Retour a l'ecran-titre ou chargement : l'acteur a ete detruit avec le monde. */
            if (s_State != State::WaitingForPlayer) {
                Logging.Log("[botw-coop] externe acteur : lokale speler buiten het spel, herinitialisatie");
                s_State = State::WaitingForPlayer;
                s_Actor = 0;
                coop::champion_fx::ForgetPuppet();
                coop::gear::RemoveAll(false); /* detruites avec le monde : on oublie sans y toucher */
                coop::weapons::RemoveAll(false);
                coop::vehicle::RemoveAll(false);
                coop::horse::RemoveAll(false);
            }
            s_InGameFrames = 0;
            return;
        }
        if (!coop::game::IsWorldReady()) {
            if (s_State == State::Requested || s_UpgradeFrame != 0)
                coop::game::CancelActorRequest(s_Handle);
            s_UpgradeFrame = 0;
            coop::champion_fx::ClearRemote();
            /* Monde en chargement (Game Over, voyage) alors que le joueur se lit encore : on retire nous-memes
               le partenaire et ses pieces, sans plus y ecrire. Garde, le jeu restait bloque sur l'ecran de
               chargement apres un Game Over (essai mk1, 2026-11-15). Il sera recree une fois le monde pret. */
            if (s_State != State::WaitingForPlayer) {
                const bool ok = s_Actor != 0 && coop::game::IsActorListed(s_Actor) && coop::game::DeleteActor(s_Actor);
                if (!ok)
                    coop::leftovers::Add(s_Actor, s_ActorId, ActorName);
                Logging.Log("[botw-coop] externe acteur : wereld wordt geladen, personage %s", s_Actor == 0 ? "absent" : ok ? "weggehaald" : "niet weggehaald");
                s_State = State::WaitingForPlayer;
                s_Actor = 0;
                coop::champion_fx::ForgetPuppet();
                coop::gear::RemoveAll(true);
                coop::weapons::RemoveAll(true);
                coop::vehicle::RemoveAll(true);
                coop::horse::RemoveAll(true);
            }
            s_InGameFrames = 0;
            return;
        }
        s_InGameFrames++;

        if (!s_LayoutLogged && s_InGameFrames > 300) {
            s_LayoutLogged = true;
            coop::game::LogPlayerActorLayout();
        }

#ifdef COOP_TEST_SPAWN_SET
        /*
         * Essai d'affichage (-DCOOP_TEST_SPAWN_SET) : ~15 s apres l'entree en jeu, pose
         * plusieurs acteurs differents en cercle a 3 m du joueur, sans les deplacer
         * ensuite, pour voir a l'ecran lesquels sont dessines. Noms presents en clair
         * dans l'executable 1.9.0.
         */
        {
            static const char* const names[] = {
                "Item_Fruit_A",            /* 0 : devant (direction +x) */
                "Obj_BreakBoxIron",        /* 1 */
                "FldObj_TorchStand",       /* 2 */
                "Obj_LiftRockWhite_A_01",  /* 3 */
                "Obj_FireWoodBundle",      /* 4 */
                "Obj_FireWoodBundle",      /* 5 (doublon : Npc_Kakariko003 est reserve au joueur distant) */
                "Animal_Kokko_B",          /* 6 */
                "Obj_BoardWood_Square_01", /* 7 */
            };
            constexpr int Count = sizeof(names) / sizeof(names[0]);
            static float spots[Count][3];
            static bool requested = false;

            if (!requested && s_InGameFrames == 450) {
                requested = true;
                for (int i = 0; i < Count; i++) {
                    const float angle = 6.2831853f * static_cast<float>(i) / static_cast<float>(Count);
                    spots[i][0] = local.m_Pos[0] + 3.0f * std::cos(angle);
                    spots[i][1] = local.m_Pos[1] + 0.5f;
                    spots[i][2] = local.m_Pos[2] + 3.0f * std::sin(angle);
                    const bool ok = coop::game::RequestCreateActorAwake(names[i], spots[i]);
                    Logging.Log("[botw-coop] test weergave %d : \"%s\" op (%.2f, %.2f, %.2f) -> %s",
                        i, names[i], static_cast<double>(spots[i][0]), static_cast<double>(spots[i][1]), static_cast<double>(spots[i][2]),
                        ok ? "gevraagd" : "GEWEIGERD");
                }
            }
            if (requested && (s_InGameFrames == 750 || s_InGameFrames == 1800)) {
                for (int i = 0; i < Count; i++) {
                    const auto actor = coop::game::FindActor(names[i], spots[i], 30.0f);
                    float pos[3] = { 0, 0, 0 };
                    if (actor != 0)
                        coop::game::GetActorPos(actor, pos);
                    Logging.Log("[botw-coop] test weergave %d : overzicht frame %lu : %s %s status=%d pos=(%.2f, %.2f, %.2f)",
                        i, s_InGameFrames, names[i], actor != 0 ? "AANWEZIG" : "AFWEZIG", coop::game::GetActorState(actor),
                        static_cast<double>(pos[0]), static_cast<double>(pos[1]), static_cast<double>(pos[2]));
                }
            }
        }
#endif

#ifdef COOP_ACTOR_DUMP
        /* Outil d'analyse : carte des acteurs proches, ~95 s puis ~200 s apres l'entree en jeu. */
        if (s_InGameFrames == 2850 || s_InGameFrames == 6000)
            coop::game::LogNearbyActors(40.0f);
#endif

        float target[12], gearTarget[12] = {}; /* gearTarget : zonder meehellen, de wapens zijn t.o.v. de echte Link gemeten */
        std::uint64_t targetTrack = 0;
        const bool hasTarget = GetTarget(local, target, targetTrack);
        if (hasTarget) {
            static coop::interp::Smooth s_Smooth;
            const float pos[3] = { target[3], target[7], target[11] };
            s_Smooth.Add(pos);
            if (s_Smooth.m_Frames >= 300) {
                Logging.Log("[botw-coop] beweging van de partner : %d beelden, schommeling %.1f%%, ongelijk %.1f%%, stil %.1f%%, vertraging %.0f ms, beeldtijd %.1f ms",
                    s_Smooth.m_Frames, static_cast<double>(100.0f * s_Smooth.m_Off / s_Smooth.m_Frames), 100.0 * s_Smooth.m_Uneven / s_Smooth.m_Frames,
                    100.0 * s_Smooth.m_Still / s_Smooth.m_Frames, static_cast<double>(s_DelayMs), s_Clock.m_Frame);
                s_Smooth.Clear();
            }
        }
        /*
         * Le personnage distant a un corps physique : pose sur le joueur local, il le pousse.
         * Les deux mondes se poussaient alors l'un l'autre (essais k9, ka, kd : les deux
         * joueurs, charges au meme point, reculaient jusqu'a tomber de la falaise).
         * On ne le pose donc jamais a moins de MinSeparation du joueur local (a plat).
         */
        if (hasTarget && !IsPuppet()) { /* CoopPlayer n'a pas de corps : rien a pousser */
            constexpr float MinSeparation = 1.2f;
            float sx = target[3] - local.m_Pos[0];
            float sz = target[11] - local.m_Pos[2];
            const float sy = target[7] - local.m_Pos[1];
            const float flatSq = sx * sx + sz * sz;
            if (flatSq < MinSeparation * MinSeparation && sy > -2.5f && sy < 2.5f) {
                float flat = std::sqrt(flatSq);
                if (flat < 0.05f) {
                    sx = 1.0f;
                    sz = 0.0f;
                    flat = 1.0f;
                }
                target[3] = local.m_Pos[0] + sx / flat * MinSeparation;
                target[11] = local.m_Pos[2] + sz / flat * MinSeparation;
                if (s_Separated++ % 300 == 0)
                    Logging.Log("[botw-coop] externe acteur : te dicht bij de lokale speler (%.2f m), weggezet op %.1f m (nr.%lu)",
                        static_cast<double>(std::sqrt(flatSq)), static_cast<double>(MinSeparation), s_Separated);
            }
        }
        if (hasTarget && IsPuppet()) {
            const float tilt = CurrentTilt();
            /* Controle : schrijft de mod de kanteling, en houdt het spel hem (opwaartse as y van de pop) ? */
            static int s_TiltLogs = 0;
            if (tilt != 0.0f && s_Actor != 0 && s_Frames % 15 == 0 && s_TiltLogs < 80) {
                s_TiltLogs++;
                float now[12];
                coop::game::GetActorMtx(s_Actor, now);
                Logging.Log("[botw-coop] externe acteur : kanteling %.0f graden, pop omhoog-y nu %.2f", static_cast<double>(tilt),
                    static_cast<double>(now[5]));
            }
            ApplyTilt(target, tilt);
            coop::puppet_fall::Apply(target, CurrentLean(), s_Fall == FallPart::Reviving ? 0 : s_FallDirection);
            std::memcpy(gearTarget, target, sizeof(gearTarget));
            LeanOnBoard(target);
        }
        const float targetPos[3] = { target[3], target[7], target[11] };
        if (!hasTarget)
            s_Arrives = true;
        else if (s_HadTarget && s_State != State::Alive
                 && std::hypot(targetPos[0] - s_LastTarget[0], targetPos[1] - s_LastTarget[1], targetPos[2] - s_LastTarget[2]) >= coop::warp_look::JumpM)
            s_Arrives = true;
        s_HadTarget = hasTarget;
        if (hasTarget)
            std::memcpy(s_LastTarget, targetPos, sizeof(s_LastTarget));

        bool inTheWay = false;
        if (coop::config::g_PartnerHide && hasTarget && coop::cutscene::IsEventActive() && coop::cutscene::Together() == coop::cutscene::Shared::None) {
            const float hx = targetPos[0] - local.m_Pos[0], hy = targetPos[1] - local.m_Pos[1], hz = targetPos[2] - local.m_Pos[2];
            const float r = s_Hidden ? EventShowM : EventHideM;
            inTheWay = hx * hx + hz * hz < r * r && std::fabs(hy) < EventHeightM;
        }
        if (inTheWay)
            s_ShowAfter = s_Frames + ShowDelayFrames;
        const bool hide = inTheWay || s_Frames < s_ShowAfter;
        if (hide != s_Hidden) {
            s_Hidden = hide;
            if (s_HideLogs++ < 200) {
                char event[48];
                coop::cutscene::LastEventName(event);
                if (hide)
                    Logging.Log("[botw-coop] externe acteur : even onder de grond (staat in onze Link tijdens %s)", event[0] ? event : "-");
                else
                    Logging.Log("[botw-coop] externe acteur : weer boven na %lu frames", s_Frames - s_HideSince);
            }
            s_HideSince = s_Frames;
        }

        /* Te ver weg : niet maken, en een bestaande pop pas 10 % verder weghalen, zodat hij op de grens niet knippert. */
        float distance = 0.0f;
        if (hasTarget) {
            const float dx = targetPos[0] - local.m_Pos[0], dy = targetPos[1] - local.m_Pos[1], dz = targetPos[2] - local.m_Pos[2];
            distance = std::sqrt(dx * dx + dy * dy + dz * dz);
        }
        const bool present = s_State == State::Alive;
        const bool tooFar = distance > static_cast<float>(coop::config::g_PartnerRangeM) * (present ? coop::parked::KeepFactor : 1.0f);

        const bool wanted = hasTarget && !hide && !tooFar;
        /* Niet beginnen tijdens een eigen gebeurtenis of tussenfilmpje ; wat al loopt of klaarstaat blijft. */
        const bool early = IsPuppet() && coop::session::g_Remote.IsActive();

        if (s_State != State::Alive)
            coop::gear::Prepare(local.m_Pos, s_State == State::Requested && s_ReadyFrame != 0 && IsPuppet());

        switch (s_State) {
            case State::WaitingForPlayer:
                /* On laisse le monde se stabiliser apres l'entree en jeu. 600 images (20 s a 30 Hz, 40 s a 15) : na elk
                   laadscherm (heiligdom, reis) verscheen de partner pas na een halve minuut (speltest 21-12-2026). */
                if (s_InGameFrames > 150) {
                    s_State = State::Idle;
                    if (s_Failures != 0) { /* nieuw geladen wereld : met schone lei */
                        s_Failures = 0;
                        s_IdleUntil = 0;
                    }
                }
                break;

            case State::Idle: {
                if (wanted && s_WaitEarly) { /* vooraf lukte het niet, nu is hij echt nodig : niet langer wachten */
                    s_WaitEarly = false;
                    s_Failures = 0;
                    s_IdleUntil = 0;
                }
                if (s_Frames < s_IdleUntil || !(wanted || early))
                    break;
                /* Vooraf : onder de grond bij onszelf ; bij het wekken krijgt hij zijn echte plek. */
                s_RequestPos[0] = wanted ? targetPos[0] : local.m_Pos[0];
                s_RequestPos[1] = wanted ? targetPos[1] : local.m_Pos[1] - DressHideDepth;
                s_RequestPos[2] = wanted ? targetPos[2] : local.m_Pos[2];
                /* Fichier du Link absent de la RomFS du mod : directement le PNJ. */
                if (IsPuppet() && coop::config::g_PuppetInstalled.load(std::memory_order_acquire) == 0) {
                    Logging.Log("[botw-coop] externe acteur : CoopPlayer niet geinstalleerd, NPC \"%s\" in de plaats", FallbackName);
                    ActorName = FallbackName;
                    if (!wanted)
                        break;
                }
                s_Handle = coop::game::ActorHandle {};
                s_HandleStatus = -2;
                if (coop::game::RequestCreateActor(ActorName, s_RequestPos, s_Handle)) {
                    s_State = State::Requested;
                    s_RequestFrame = s_Frames;
                    s_RequestMs = coop::clock::NowMs();
                    s_ReadyFrame = 0;
                    s_RequestEarly = !wanted;
                    Logging.Log("[botw-coop] externe acteur : aanmaken van \"%s\" gevraagd op (%.2f, %.2f, %.2f)%s",
                        ActorName, static_cast<double>(s_RequestPos[0]), static_cast<double>(s_RequestPos[1]), static_cast<double>(s_RequestPos[2]),
                        s_RequestEarly ? ", vooraf" : "");
                } else if (ActorName != FallbackName) {
                    Logging.Log("[botw-coop] externe acteur : het spel weigerde het aanmaken van \"%s\", terugval op \"%s\"", ActorName, FallbackName);
                    ActorName = FallbackName;
                } else {
                    Recover("geweigerd bij de aanvraag", -1, false);
                }
                break;
            }

            case State::Requested: {
                /* De pop is voor elke partner en elke plek dezelfde : verbergen, afstand of een andere scene stopt het laden niet. */
                if (!wanted && !early) {
                    coop::game::CancelActorRequest(s_Handle);
                    s_State = State::Idle;
                    break;
                }
#ifdef COOP_TEST_PUPPET_FAIL
                /* Essai : pour les N premieres demandes du Link, on fait comme s'il n'apparaissait pas. */
                const bool simulateFail = IsPuppet() && s_PuppetFailures < COOP_TEST_PUPPET_FAIL;
#else
                constexpr bool simulateFail = false;
#endif
                const int status = coop::game::GetHandleStatus(s_Handle);
                if (status != s_HandleStatus) {
                    if (status != 1 && status != 2)
                        Logging.Log("[botw-coop] externe acteur : aanmaken van \"%s\" : status van de eenheid %d -> %d (handvatmislukking %d) na %lu frames",
                            ActorName, s_HandleStatus, status, s_Handle.m_Failed ? 1 : 0, s_Frames - s_RequestFrame);
                    s_HandleStatus = status;
                }
                if (status == 2 && s_ReadyFrame == 0 && !simulateFail) {
                    s_ReadyFrame = s_Frames;
                    s_Loads++;
                    Logging.Log("[botw-coop] externe acteur : laadtijd \"%s\" %lu beelden, %lu ms (nr.%d sinds de start, %s)", ActorName,
                        s_Frames - s_RequestFrame, coop::clock::NowMs() - s_RequestMs, s_Loads, s_RequestEarly ? "vooraf" : "partner in de buurt");
                }
                if (s_ReadyFrame == 0 && s_Frames != s_RequestFrame && (s_Frames - s_RequestFrame) % 300 == 0)
                    Logging.Log("[botw-coop] externe acteur : \"%s\" laadt nog (%lu beelden, %lu ms, status %d)", ActorName,
                        s_Frames - s_RequestFrame, coop::clock::NowMs() - s_RequestMs, status);
                const auto ready = status == 2 ? coop::game::GetReadyActor(s_Handle) : 0;
                if (s_ReadyFrame != 0 && ready != 0 && !wanted)
                    break; /* klaar, slaapt tot hij nodig is */
                /* Pret : le jeu le detache de la poignee et le reveille. */
                std::uintptr_t actor = 0;
                if (!simulateFail && status == 2)
                    actor = coop::game::ReleaseAndWakeActor(s_Handle);
                /* Echec signale par le jeu (pas d'acteur, annule, poignee en echec) : inutile d'attendre. */
                const bool reportedFailure = !simulateFail && actor == 0 && (s_Handle.m_Failed || status == 3 || status == 5);
                /* Traag laden is geen weigering : dan blijft de naam. De proef hierboven krijgt nooit een antwoord, dus een korte grens. */
                const std::uint64_t limit = simulateFail ? 600u : IsPuppet() ? PuppetLoadLimit : 1800u;
                if (actor != 0) {
                    s_TargetTrack = targetTrack;
                    if (s_RequestEarly) { /* onder zijn echte plek ; het volgende beeld zet hem neer zodra zijn kleren er zijn */
                        float below[12];
                        std::memcpy(below, target, sizeof(below));
                        below[7] -= DressHideDepth;
                        coop::game::SetActorMtx(actor, below);
                    }
                    coop::leftovers::Forget(actor);
                    s_Actor = actor;
                    s_ActorId = 0;
                    s_Missing = 0;
                    s_State = State::Alive;
                    s_AliveSince = s_Frames;
                    if (IsPuppet())
                        s_PuppetFailures = 0;
                    s_AsleepFrames = 0;
                    s_HasWritten = false;
                    s_LastAttentionRc = 0;
                    s_Sequence = nullptr;
                    s_Candidate = nullptr;
                    s_UpgradeFrame = 0;
                    s_UpgradeLast = s_Frames;
                    ForgetMoves();
                    float pos[3];
                    coop::game::GetActorPos(actor, pos);
                    Logging.Log("[botw-coop] externe acteur : GEMAAKT na %lu frames (%lu klaargestaan), acteur=%lx naam=\"%s\" pos=(%.2f, %.2f, %.2f), afstand %.0f m",
                        s_Frames - s_RequestFrame, s_Frames - s_ReadyFrame, actor, coop::game::GetActorName(actor),
                        static_cast<double>(pos[0]), static_cast<double>(pos[1]), static_cast<double>(pos[2]), static_cast<double>(distance));
                } else if (s_ReadyFrame != 0) {
                    /* Stond klaar maar is niet meer te wekken (het spel ruimde hem op). */
                    coop::game::CancelActorRequest(s_Handle);
                    s_State = State::Idle;
                    Recover(status != 2 ? "stond klaar en is weg" : ready == 0 ? "stond klaar, maar het spel heeft hem opgeruimd"
                        : "stond klaar, maar laat zich niet wekken", status, !wanted);
                } else if (IsPuppet() && !reportedFailure && !simulateFail && s_Frames - s_RequestFrame > limit) {
                    coop::game::CancelActorRequest(s_Handle);
                    s_State = State::Idle;
                    Recover("na 3600 beelden nog niet geladen en niet geweigerd", status, !wanted);
                } else if (reportedFailure || s_Frames - s_RequestFrame > limit) {
                    /* Pas apparu : on redemandera (le jeu a pu annuler la creation). CoopPlayer
                       installe : nouvel essai, repli sur le PNJ apres PuppetRetries echecs de suite
                       (ou tout de suite si on ne sait pas s'il est installe). */
                    coop::game::CancelActorRequest(s_Handle); /* anders kan er later nog een losse pop verschijnen */
                    s_State = State::Idle;
                    if (simulateFail) {
                        /* L'acteur ignore existe peut-etre : on le retire pour ne pas laisser de doublon. */
                        const auto orphan = coop::game::FindActor(ActorName, s_RequestPos, 8.0f);
                        Logging.Log("[botw-coop] externe acteur : test, gesimuleerde mislukking (acteur %s)",
                            orphan == 0 ? "absent" : coop::game::DeleteActor(orphan) ? "genegeerd en weggehaald" : "genegeerd, niet weggehaald");
                    }
                    bool fallback = false;
                    if (IsPuppet()) {
                        s_PuppetFailures++;
                        fallback = coop::config::g_PuppetInstalled.load(std::memory_order_acquire) != 1
                                   || s_PuppetFailures >= PuppetRetries;
                    }
                    Logging.Log("[botw-coop] externe acteur : MISLUKT aanmaken van \"%s\" (niet gevonden na %lu frames, mislukking %d), %s",
                        ActorName, s_Frames - s_RequestFrame, s_PuppetFailures, fallback ? "terugval op de NPC" : "nieuwe poging");
                    if (!IsPuppet())
                        Recover("ook de NPC lukt niet", status, false); /* anders elk beeld een nieuwe aanvraag */
                    else if (fallback)
                        ActorName = FallbackName;
                    else
                        ActorName = NextPuppetName(); /* nom suivant : le jeu peut refuser un nom pour la session */
                }
                break;
            }

            case State::Alive: {
                /* L'acteur peut avoir ete detruit par le jeu (distance, changement de zone). */
                const auto seen = coop::leftovers::Check(s_Actor, s_ActorId, s_Missing, ActorName);
                if (seen == coop::leftovers::Seen::Wait) {
                    /* Net gemaakt of een beeld niet in de lijst : nog niet weg. Vergeten kan een tweede Link laten staan (zoals de spookmotor, leftovers.hpp). */
                    if (s_Missing == 1)
                        Logging.Log("[botw-coop] externe acteur : even niet te vinden (%lu frames na het maken)", s_Frames - s_AliveSince);
                    break;
                }
                if (seen == coop::leftovers::Seen::Gone || coop::game::GetActorState(s_Actor) == 3) {
                    coop::leftovers::Add(s_Actor, s_ActorId, ActorName);
                    /* Detruit peu apres sa creation (essais rn5 a rn9 : partenaire sauvegarde a un endroit ou le jeu
                       retire aussitot son personnage, « code -11 ») : sans attente, recree a chaque image, des
                       centaines de fois, jusqu'a corrompre la memoire du jeu (rn9). Attente croissante (1 s, 2 s, ...
                       30 s au plus) tant que les destructions rapides se suivent. Valeurs : choix, pas des mesures. */
                    if (s_Frames - s_AliveSince < QuickDeathFrames)
                        s_QuickDeaths++;
                    else
                        s_QuickDeaths = 0;
                    std::uint64_t wait = 0;
                    if (s_QuickDeaths > 0) {
                        const int shift = s_QuickDeaths - 1 < 5 ? s_QuickDeaths - 1 : 5;
                        wait = 30ull << shift;
                        if (wait > 900)
                            wait = 900;
                    }
                    s_IdleUntil = s_Frames + wait;
                    if (s_QuickDeaths <= 5 || s_QuickDeaths % 20 == 0)
                        Logging.Log("[botw-coop] externe acteur : de acteur is niet meer geldig (afstand %.0f m), hij wordt opnieuw gemaakt (snelle vernietiging nr.%d, wachttijd %lu frames)",
                            static_cast<double>(distance), s_QuickDeaths, wait);
                    if (s_UpgradeFrame != 0)
                        coop::game::CancelActorRequest(s_Handle);
                    s_Actor = 0;
                    coop::champion_fx::ForgetPuppet();
                    s_State = State::Idle;
                    RetryPuppet();
                    coop::gear::RemoveAll(true);
                    coop::weapons::RemoveAll(true);
                    coop::vehicle::RemoveAll(true);
                    coop::horse::RemoveAll(true);
                    break;
                }

                /* Gemaakt, maar het spel laat hem slapen (BaseProc-status 2) : dan is de partner onzichtbaar. Na 3 s spelen opnieuw. */
                if (coop::game::GetActorState(s_Actor) != 2 || coop::game::PauseReasons() != 0 || coop::cutscene::IsEventActive())
                    s_AsleepFrames = 0;
                else if (++s_AsleepFrames > 90) {
                    const bool ok = coop::game::DeleteActor(s_Actor);
                    if (!ok)
                        coop::leftovers::Add(s_Actor, s_ActorId, ActorName);
                    if (s_UpgradeFrame != 0)
                        coop::game::CancelActorRequest(s_Handle);
                    s_UpgradeFrame = 0;
                    s_AsleepFrames = 0;
                    s_Actor = 0;
                    coop::champion_fx::ForgetPuppet();
                    s_State = State::Idle;
                    coop::gear::RemoveAll(true);
                    coop::weapons::RemoveAll(true);
                    coop::vehicle::RemoveAll(true);
                    coop::horse::RemoveAll(true);
                    Recover(ok ? "bleef slapen, weggehaald" : "bleef slapen, niet weggehaald", 2, false);
                    break;
                }
                if (s_Failures != 0 && s_AsleepFrames == 0 && s_Frames - s_AliveSince >= QuickDeathFrames) {
                    Logging.Log("[botw-coop] externe acteur : hersteld na %d mislukking(en)", s_Failures);
                    s_Failures = 0;
                }

                if (!hasTarget || targetTrack != s_TargetTrack || tooFar) {
                    /* Valt hij weg terwijl wij hem zien staan, dan lost hij eerst op waar hij stond. */
                    if (IsPuppet() && s_HasWritten && !s_Dressing
                        && std::hypot(s_LastWritten[0] - local.m_Pos[0], s_LastWritten[1] - local.m_Pos[1], s_LastWritten[2] - local.m_Pos[2]) < coop::warp_look::SeenM
                        && s_Look.Vanish(s_Actor, coop::clock::NowMs())) {
                        ApplyLook();
                        break;
                    }
                    s_Arrives = true;
                    if (s_UpgradeFrame != 0)
                        coop::game::CancelActorRequest(s_Handle);
                    const bool ok = coop::game::DeleteActor(s_Actor);
                    if (hasTarget && targetTrack == s_TargetTrack)
                        Logging.Log("[botw-coop] externe acteur : te ver weg (afstand %.0f m), personage %s", static_cast<double>(distance),
                            ok ? "weggehaald" : "niet weggehaald (spel weigert)");
                    else
                        Logging.Log("[botw-coop] externe acteur : positie van de partner niet beschikbaar of andere scene, personage %s",
                            ok ? "weggehaald" : "niet weggehaald (spel weigert)");
                    coop::gear::RemoveAll(true, true);
                    coop::weapons::RemoveAll(true);
                    coop::vehicle::RemoveAll(true);
                    coop::horse::RemoveAll(true);
                    s_Actor = 0;
                    coop::champion_fx::ForgetPuppet();
                    s_State = State::Idle;
                    RetryPuppet();
                    break;
                }

                if (ActorName == FallbackName && coop::config::g_PuppetInstalled.load(std::memory_order_acquire) == 1) {
                    if (s_UpgradeFrame == 0 && s_Frames - s_UpgradeLast > UpgradeEvery) {
                        s_UpgradeLast = s_Frames;
                        coop::game::GetActorPos(s_Actor, s_UpgradePos);
                        s_Handle = coop::game::ActorHandle {};
                        const char* name = NextPuppetName();
                        if (coop::game::RequestCreateActor(name, s_UpgradePos, s_Handle)) {
                            s_UpgradeFrame = s_Frames;
                            Logging.Log("[botw-coop] externe acteur : terugval-NPC staat er, nieuwe poging voor Link (\"%s\")", name);
                        }
                    } else if (s_UpgradeFrame != 0) {
                        const int status = coop::game::GetHandleStatus(s_Handle);
                        const auto link = status == 2 ? coop::game::ReleaseAndWakeActor(s_Handle) : 0;
                        if (link == 0 && (s_Handle.m_Failed || status == 3 || status == 5)) {
                            Logging.Log("[botw-coop] externe acteur : nieuwe poging voor Link geweigerd door het spel (status %d, handvatmislukking %d), NPC behouden",
                                status, s_Handle.m_Failed ? 1 : 0);
                            s_UpgradeFrame = 0;
                        } else if (link != 0) {
                            const bool ok = coop::game::DeleteActor(s_Actor);
                            Logging.Log("[botw-coop] externe acteur : Link verschenen na %lu frames, hij vervangt de NPC (%s)",
                                s_Frames - s_UpgradeFrame, ok ? "NPC weggehaald" : "NPC niet weggehaald");
                            coop::leftovers::Forget(link);
                            s_Actor = link;
                            s_ActorId = 0;
                            s_Missing = 0;
                            s_AliveSince = s_Frames;
                            ActorName = PuppetNames[s_PuppetVariant];
                            s_PuppetFailures = 0;
                            s_HasWritten = false;
                            s_LastAttentionRc = 0;
                            s_Sequence = nullptr;
                            s_Candidate = nullptr;
                            s_UpgradeFrame = 0;
                            ForgetMoves();
                            break;
                        } else if (s_Frames - s_UpgradeFrame > PuppetLoadLimit) {
                            Logging.Log("[botw-coop] externe acteur : Link nog steeds niet gevonden na %lu frames, NPC behouden", s_Frames - s_UpgradeFrame);
                            coop::game::CancelActorRequest(s_Handle); /* anders kan er later nog een losse Link verschijnen */
                            s_UpgradeFrame = 0;
                        }
                    }
                }

                /*
                 * Avant d'ecrire, on relit : si la position differe de ce qu'on avait
                 * ecrit a l'image precedente, le jeu (IA, physique) a deplace l'acteur.
                 */
                float before[3];
                coop::game::GetActorPos(s_Actor, before);
                if (s_HasWritten) {
                    const float dx = before[0] - s_LastWritten[0];
                    const float dy = before[1] - s_LastWritten[1];
                    const float dz = before[2] - s_LastWritten[2];
                    if (dx * dx + dy * dy + dz * dz > 0.0001f)
                        s_GameMoved++;
                }

#ifdef COOP_ATT_DUMP
                if (s_Writes == 120 || s_Writes == 3000)
                    coop::game::LogAttention(s_Actor);
#endif
                bool sequencePlayed = IsPuppet() && UpdateSequence(s_Actor);
                if (s_HorseRestart && IsPuppet() && GameMs() >= s_ActionUntilMs) {
                    s_HorseRestart = false;
                    if (!sequencePlayed && s_Sequence != nullptr && std::strncmp(s_Sequence, "Horse", 5) == 0)
                        sequencePlayed = coop::game::PlayActorSequence(s_Actor, s_Sequence);
                }

                /* Le personnage du joueur distant n'est pas un PNJ a qui parler : on retire
                   ses interactions (invite « Parler », verrouillage). Refait a chaque image,
                   au cas ou le jeu les retablirait. CoopPlayer n'en a pas (AttentionUser Dummy). */
                if (!IsPuppet()) {
                    const int n = coop::game::DisableActorAttention(s_Actor);
                    if (n != 0 && n != s_LastAttentionRc) {
                        s_LastAttentionRc = n;
                        Logging.Log(n > 0 ? "[botw-coop] externe acteur : %d interactie(s) weggehaald (geen Praten-prompt meer)"
                                          : "[botw-coop] externe acteur : interacties niet weggehaald (code %d)", n);
                    }
                }
#ifdef COOP_POS_SITES
                if (s_Writes == 120)
                    coop::game::LogPositionSites(s_Actor);
#endif

                if (hasTarget) {
                    float jump = 0.0f;
                    if (s_HasWritten) {
                        const float dx = targetPos[0] - s_LastWritten[0];
                        const float dy = targetPos[1] - s_LastWritten[1];
                        const float dz = targetPos[2] - s_LastWritten[2];
                        const float stepSq = dx * dx + dy * dy + dz * dz;
                        jump = std::sqrt(stepSq);
                        if (stepSq > s_MaxStepSq)
                            s_MaxStepSq = stepSq;
                    }
                    /* Pantin tout juste (re)cree : cache sous le sol, avec ses pieces, jusqu'a ce que ses
                       vetements soient poses (au plus gear::LostPatience). Ils apparaissent ensemble. */
                    if (IsPuppet()) {
                        if (s_DressFrame != s_AliveSince) {
                            s_DressFrame = s_AliveSince;
                            s_DressMs = coop::clock::NowMs();
                            s_WasDressed = false;
                        }
                        s_WasDressed |= coop::gear::Dressed();
                        const bool waiting = !s_WasDressed && !coop::gear::LostPatience(s_DressMs);
                        if (waiting) {
                            target[7] -= DressHideDepth;
                            gearTarget[7] -= DressHideDepth;
                        }
                        if (waiting != s_Dressing) {
                            s_Dressing = waiting;
                            if (!waiting)
                                Logging.Log("[botw-coop] externe acteur : kleren %s na %lu frames, %lu ms, pop zichtbaar", s_WasDressed ? "klaar" : "NIET klaar",
                                    s_Frames - s_AliveSince, coop::clock::NowMs() - s_DressMs);
                        }
                    }
                    if (hide) {
                        target[7] -= DressHideDepth;
                        gearTarget[7] -= DressHideDepth;
                    }
                    /* Le jeu recalcule mMtx depuis la physique : on deplace le corps, et
                       mMtx seulement si l'acteur n'a pas de corps exploitable. */
                    int rc = coop::game::SetActorBodyTransform(s_Actor, target);
                    if (rc != 0) {
                        const int rc2 = coop::game::SetActorCharacterPos(s_Actor, target, s_Writes == 0);
                        rc = rc2 > 0 ? 100 + rc2 : rc * 10 + rc2;
                        if (rc2 <= 0)
                            coop::game::SetActorMtx(s_Actor, target);
                    }
                    if (rc != s_LastBodyRc) {
                        s_LastBodyRc = rc;
                        Logging.Log("[botw-coop] externe acteur : verplaatsing via het fysieke lichaam -> code %d", rc);
                    }
                    s_LastWritten[0] = targetPos[0];
                    s_LastWritten[1] = targetPos[1];
                    s_LastWritten[2] = targetPos[2];
                    s_HasWritten = true;
                    s_Writes++;

                    /* Armure du partenaire, posee sur le pantin (gear.hpp). Une piece qui apparait
                       fait relancer la sequence du pantin : corps et armure repartent ensemble. */
                    /* Lopende benen gaan door op hetzelfde beeld (build_puppet.py, CONNECTED) en een nieuw stuk loopt nog niet gelijk.
                       Daarom eerst een beeld "Rest" voor alles ; daarna begint de reeks bij allemaal op beeld 0. */
                    const bool viaRest = GameMs() >= s_ActionUntilMs && s_Between == nullptr && !coop::puppet_pose::Riding(coop::anim_state::g_Remote.load());
                    const char* const joinWith = viaRest && s_Sequence != nullptr ? "Rest" : s_Sequence;
                    if (IsPuppet() && coop::gear::OnFramePuppet(s_Actor, target, s_Sequence, sequencePlayed, joinWith)
                        && s_Sequence != nullptr) {
                        coop::game::PlayActorSequence(s_Actor, joinWith);
                        if (viaRest) {
                            s_Candidate = s_Sequence;
                            s_CandidateFrames = 3;
                        }
                        s_Sequence = joinWith;
                        sequencePlayed = true;
                    }
                    /* Armes, bouclier, arc : poses dans le repere du pantin (weapons.hpp). */
                    if (IsPuppet()) {
                        coop::weapons::OnFramePuppet(s_Actor, gearTarget);
                        coop::rune_share::OnFramePuppet(gearTarget);
                        coop::vehicle::OnFramePuppet(target);
                        if (s_Dressing)
                            target[7] += DressHideDepth; /* het paard wacht niet onder de grond op de kleren */
                        s_HorseRestart |= coop::horse::OnFramePuppet(target, s_Sequence, sequencePlayed, s_LastMove.m_Flat);
                        s_Look.Back(coop::clock::NowMs());
                        if (jump > 0.0f)
                            s_Look.Moved(s_Actor, coop::clock::NowMs(), jump);
                        if (s_Arrives && !s_Dressing) {
                            s_Arrives = false;
                            if (distance < coop::warp_look::SeenM)
                                s_Look.New(s_Actor, coop::clock::NowMs());
                        }
                        ApplyLook();
                    }
                }

                if (IsPuppet()) {
                    coop::champion_fx::PlayPending(s_Actor);
                    coop::puppet_look::OnFrame(s_Actor, coop::game::GetActorId(s_Actor), s_Sequence, sequencePlayed, coop::anim_state::g_Remote.load());
                }

                if (s_Frames % 60 == 0 && distance > 40.0f)
                    LogDrawn(s_Actor, distance);
                if (s_Frames % 150 == 0) {
                    Logging.Log("[botw-coop] externe acteur : levend status=%d gelezen=(%.2f, %.2f, %.2f) pos=(%.2f, %.2f, %.2f) voor=(%.2f, %.2f) | schrijfacties=%lu geinterpoleerd=%lu bevroren=%lu vooruit=%lu max stap=%.3f m | verplaatst door het spel=%lu | vertraging=%.0f ms",
                        coop::game::GetActorState(s_Actor),
                        static_cast<double>(before[0]), static_cast<double>(before[1]), static_cast<double>(before[2]),
                        static_cast<double>(targetPos[0]), static_cast<double>(targetPos[1]), static_cast<double>(targetPos[2]),
                        static_cast<double>(target[2]), static_cast<double>(target[10]),
                        s_Writes, s_Interpolated, s_Held, s_Ahead, static_cast<double>(std::sqrt(s_MaxStepSq)), s_GameMoved, static_cast<double>(s_AvgIntervalMs));
                    s_MaxStepSq = 0.0f;
                }
                break;
            }
        }
    }

    void PredictHitReaction(int level, const float attacker[3], int windowMs) {
        s_HitWindowMs.store(windowMs, std::memory_order_relaxed);
        for (int i = 0; i < 3; i++)
            s_HitFrom[i].store(attacker[i], std::memory_order_relaxed);
        s_HitLevel.store(level, std::memory_order_relaxed);
        s_HitReq.fetch_add(1, std::memory_order_release);
    }

    bool PuppetPos(float out[3]) {
        if (s_Actor == 0 || !coop::game::IsActorListed(s_Actor) || coop::game::GetActorState(s_Actor) == 3)
            return false;
        coop::game::GetActorPos(s_Actor, out);
        return std::isfinite(out[0]) && std::isfinite(out[1]) && std::isfinite(out[2]);
    }

}
