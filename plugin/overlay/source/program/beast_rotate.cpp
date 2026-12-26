#include "beast_rotate.hpp"
#include "rotation_pending.hpp"

#include "clock.hpp"
#include "config.hpp"
#include "cutscene.hpp"
#include "flags.hpp"
#include "game.hpp"
#include "players.hpp"
#include "player_rows.hpp"
#include "session.hpp"
#include "warp.hpp"

#include "lib.hpp"
#include <lib/log/logger_mgr.hpp>
#include <lib/util/sys/modules.hpp>

#include <algorithm>
#include <cmath>
#include <cstring>

namespace coop::beast_rotate {

    namespace {
        /*
         * BOTW 1.9.0, mesure sur notre image de main (2026-11-17, NOTES 5.84), recalage sur la decompilation
         * zeldaret/botw 1.5.0 (analyse Codex relue, desassemblage dans build/dumps) :
         *  - DungeonRotateBase::calc_ a main+0x6333e8 (appele en premier par DungeonRotateApp::calc_, main+0x632814 ;
         *    DunegonRotateWait::calc_ ne fait que l'appeler) ;
         *  - DungeonRotateBase::applyRotation(action, const float r[3], bool sens) a main+0x633638 ; dans
         *    DungeonRotateApp::calc_ (main+0x63287c-0x6328b0) : r = axe(+0x70) * angle(+0x80), sens = cible < angle ;
         *  - action+0x08 : acteur proprietaire ; +0x70 : axe (3 floats, tire de la matrice de placement) ;
         *    +0x80 : angle courant en radians (vu en jeu, essai rt5 : 25 degres = TiltAngle de Vah Medoh).
         */
        constexpr std::uintptr_t BaseCalc = 0x6333e8;
        constexpr std::uintptr_t ApplyRotation = 0x633638;
        constexpr std::uintptr_t Action_Owner = 0x08;
        constexpr std::uintptr_t Action_Axis = 0x70;
        constexpr std::uintptr_t Action_Angle = 0x80;
        constexpr std::uintptr_t Action_Speed = 0x88;  /* vitesse visee (TiltAngularSpeed * pi/180), analyse Codex ; rf3 : 0,45 */
        constexpr float MaxStepCap = 1.0f * 3.14159265f / 180.0f;
#ifdef COOP_TEST_LOG_ROTTAG
        /* OUTIL DE TEST : cible de l'action (analyse Codex sur la decompilation 1.5.0, NOTES 5.84). Mesure rn8 :
           pendant un mouvement, c'est bien la cible (J1 : -90 puis -180) ; a la fin du mouvement, 0. L'aligner
           chez celui qui suit ne change pas la cible de sa commande suivante (calculee ailleurs, a partir de 0). */
        constexpr std::uintptr_t Action_Target = 0xd8;

        float ReadTarget(std::uintptr_t action) {
            if (!coop::game::CanReadMemory(action + Action_Target, 4))
                return NAN;
            return *reinterpret_cast<const float*>(action + Action_Target);
        }
#endif
        constexpr std::uintptr_t Actor_HashId = 0x640; /* actActor.h 1.5.0, verifie en 1.9.0 (NOTES 5.81) */

        /*
         * Rattrapage chez le joueur qui suit : 0,15 degre par appel (le jeu tourne a 0,1 degre par image,
         * essai rt5) ; un saut brusque pourrait projeter Link (vitesses du groupe physique). Choix, pas une mesure.
         */
        constexpr float MaxStep = 0.15f * 3.14159265f / 180.0f;
        constexpr float Epsilon = 0.0005f;       /* ~0,03 degre */
        constexpr int OwnMoveHold = 60;          /* appels sans mouvement avant de rendre la main */
        constexpr int SendCooldown = 5;          /* appels entre deux envois pendant un mouvement */
        constexpr int PriorityGrace = 90;        /* appels apres notre mouvement pendant lesquels il a priorite */
        constexpr std::uint64_t ResendEvery = 120; /* images : renvoi de l'angle par celui qui l'a donne */

        /*
         * Drapeaux d'etat de l'inclinaison, poses par le jeu quand la Creature a fini de tourner (essai rt3 :
         * RemainsWind_RotHorizontal 1 -> 0, RotLeft 0 -> 1). Non sauvegardes, donc pas partages par flags.cpp ;
         * l'appli de la tablette s'y fie (essai rt7 : J2 incline par le reseau, drapeaux restes « a plat » ->
         * sa commande ne faisait rien). Recopies chez celui qui suit une fois l'angle atteint. Les declencheurs
         * (RemainsWind_Rotate, RemainsFire_RotateTo0/90) ne sont pas recopies. Hachages : catalogue des drapeaux.
         */
        struct Beast {
            const char* m_Suffix;          /* fin du nom de l'acteur DungeonRotateTag* */
            int m_Count;
            std::uint32_t m_Flags[3];
            /*
             * Vah Rudania (NOTES 5.86) : rattrapage a la vitesse du jeu (+0x88), et points surs ou reposer Link
             * de celui qui suit apres une chute (Demo048_0). Chez celui qui commande, le jeu cree pendant la
             * rotation les PlayerSetComebackPositionTag de la carte RemainsFire_Static (0, 15, 77) et
             * (0, 24.5, -68.5) ; chez celui qui suit, non (rotation par applyRotation), et le retour au point sur
             * le remet a sa derniere position au sol, sur la Creature tournee : boucle (essais rf1 a rf4).
             */
            bool m_GameSpeed;
            int m_SafeCount;
            float m_Safe[2][3];
            /*
             * Partie precise (HashId de l'etiquette), 0 = toutes. Vah Naboris : trois DungeonRotateTagRemainsElec
             * (carte RemainsElectric_Static, CtrlDgnRemainsElectricBodyPart 0/1/2, TiltAngularSpeed 0,5), un
             * drapeau RemainsElectric_DrumNRotate0 chacune. Vu en jeu : partie 0 (4ba1a76b) <-> Drum1Rotate0
             * (rn5), partie 1 (53ef2929) <-> Drum2Rotate0 et partie 2 (cb98e7f9) <-> Drum3Rotate0 (rn11 :
             * rotation a -90, drapeau 1 -> 0 chez J1, recopie et compteur de tablette chez J2).
             */
            std::uint32_t m_PartHash;
            /*
             * Vah Naboris : numero du tambour (CtrlDgnRemainsElectricBodyPart), -1 sinon. La base d'une commande
             * est un compteur de la tablette, pas l'angle de l'action (enquete Codex, verifiee par Claude au
             * desassemblage 1.9.0) : UI = *(main+0x1e17020), compteur int UI+0xd54+4*tambour (lecteurs
             * main+0xe80470.. ; choix d'un quart de tour main+0xdf32d4 : q = q > 2 ? 0 : q+1) ; l'IA
             * DungeonRotateTag4ElecApp le convertit (main+0x838eb8..) : 0 -> 0, 3 -> 90, 2 -> 180, 1 -> -90 degres.
             * Chez celui qui suit, il restait a 0 : sa commande suivante faisait 270 degres (essai rn8).
             */
            int m_Part;
        };
        constexpr Beast Beasts[] = {
            { "RemainsWind", 3, { 0x12ed3309 /* RotHorizontal */, 0xeaf74b05 /* RotLeft */, 0x8759f85d /* RotRight */ }, false, 0, {}, 0, -1 },
            { "RemainsFire", 2, { 0x4283f75d /* Rotate0 */, 0x3081cad6 /* Rotate90 */, 0 }, true, 2,
                { { 0.0f, 15.0f, 77.0f }, { 0.0f, 24.5f, -68.5f } }, 0, -1 },
            /* Vah Ruta (slurf) : geen statusvlaggen, wel de snelheid van het spel ; de stand zelf : WaterAppCalcHook. */
            { "RemainsWater", 0, { 0, 0, 0 }, true, 0, {}, 0, -1 },
            { "RemainsElec", 1, { 0x9cfbb6b2 /* Drum1Rotate0 */, 0, 0 }, true, 0, {}, 0x4ba1a76b, 0 },
            { "RemainsElec", 1, { 0x1274b151 /* Drum2Rotate0 */, 0, 0 }, true, 0, {}, 0x53ef2929, 1 },
            { "RemainsElec", 1, { 0xdedeb1cf /* Drum3Rotate0 */, 0, 0 }, true, 0, {}, 0xcb98e7f9, 2 },
        };

        /*
         * Repose apres chute (Creatures a points surs). Fenetre ouverte a chaque pas de rattrapage ; dans la
         * fenetre, un Demo048_0 local arme la repose ; le retour au point sur du jeu se voit comme un saut de
         * position (plus de RespawnJump metres d'une image a l'autre) ; Link est alors pose au point sur le plus
         * proche (0,5 m au-dessus), par warp::PlaceAt. Valeurs : choix, pas des mesures.
         */
        constexpr std::uint64_t RescueWindowMs = 30000;
        constexpr std::uint64_t RescueWaitMs = 20000;  /* Demo048_0 sans saut vu : on abandonne */
        constexpr float RespawnJump = 20.0f;
        /* Binnen in een draaiend Beest val je door tot game over : het spel zet je alleen terug na een val naar buiten. Zoveel
           meter lager dan bij Demo048_0 : meteen zelf terugzetten. Gemeten en gekozen in botw-coop, commit 71f64e4. */
        constexpr float FallRescue = 5.0f;
        constexpr int MaxRescues = 4;                   /* par fenetre */
        std::atomic<std::uint64_t> s_RescueUntilMs { 0 };
        std::atomic<int> s_RescueBeast { -1 };
        /* Etiquette de rotation qui a ouvert la fenetre (adresse + HashId) : la repose n'a lieu que si elle existe
           encore (relecture Codex : sinon, apres un changement de carte dans la fenetre, Link pouvait etre pose aux
           coordonnees de Rudania dans une autre Creature). */
        std::atomic<std::uintptr_t> s_RescueOwner { 0 };
        std::atomic<std::uint32_t> s_RescueOwnerHash { 0 };
        constexpr int NumBeasts = sizeof(Beasts) / sizeof(Beasts[0]);

        /* Ecart d'angle le plus court, dans [-pi, pi] : les tambours de Vah Naboris tournent sans butee et le jeu
           ecrit -180 degres comme 180 (essai rn6 : J1 -90 -> 180 ; sans repli, J2 parti de -91 repartait par 271
           degres dans l'autre sens). Sans effet pour Medoh, Ruta et Rudania (ecarts de moins de 180 degres). */
        float AngleDiff(float to, float from) {
            return std::remainder(to - from, 6.28318531f);
        }

        /*
         * Vah Naboris, vloeren op een handslinger (kaart RemainsElectric_Static) : DungeonRotateTagContinue draait in stappen
         * van 45 graden zolang de slinger (DgnObj_SwitchCapstan_B_01) een signaal geeft. Dat signaal komt uit de draaisnelheid
         * van de slinger ; bij wie alleen de stand van de partner overneemt, blijft het waarschijnlijk uit. De hoek reist
         * daarom ook als DROT. De laatste twee etiketten draaien dezelfde vloer (FieldBodyGroup 11), elk een kant op.
         * De heen en weer draaiende delen (DungeonRotateTagShuttle) volgen uit de stroomschakelaars en gaan niet mee : hun doel is
         * huidige hoek +/- TiltAngle, een hoek van buiten zou ze te ver laten draaien.
         */
        constexpr std::uint32_t ContinueTags[] = { 0x3ca4aaca, 0xae54b9ae, 0x49be5a89, 0x661bdf64 };
        constexpr std::uint64_t EchoFrames = 60; /* onze vloer beweegt zo kort na de partner : zijn draai, niet de onze */

        bool IsContinue(std::uint32_t hash) {
            for (std::uint32_t h : ContinueTags)
                if (h == hash)
                    return true;
            return false;
        }

        /* Andere etiket van dezelfde vloer, 0 als er geen is. */
        std::uint32_t TwinOf(std::uint32_t hash) {
            return hash == ContinueTags[2] ? ContinueTags[3] : hash == ContinueTags[3] ? ContinueTags[2] : 0;
        }

        /* Statusvlaggen die bij een eindhoek horen (zelfde bits als Beast::m_Flags), -1 bij een tussenhoek. */
        int MaskOf(int beast, float angle) {
            const Beast& b = Beasts[beast];
            constexpr float Deg = 3.14159265f / 180.0f, Tol = 0.002f;
            const float a = AngleDiff(angle, 0.0f);
            if (b.m_Count == 0)
                return -1;
            if (std::fabs(a) < Tol)
                return 1;
            if (b.m_Part >= 0)
                return std::fabs(std::remainder(a, 90.0f * Deg)) < Tol ? 0 : -1;
            const float tilt = (b.m_Count == 3 ? 25.0f : 90.0f) * Deg; /* TiltAngle van Medoh en Rudania */
            if (std::fabs(a - tilt) < Tol)
                return 2;
            return b.m_Count == 3 && std::fabs(a + tilt) < Tol ? 4 : -1;
        }

        int BeastOf(const char* name, std::uint32_t hash) {
            for (int i = 0; i < NumBeasts; i++)
                if (std::strstr(name, Beasts[i].m_Suffix) != nullptr && (Beasts[i].m_PartHash == 0 || Beasts[i].m_PartHash == hash))
                    return i;
            return -1;
        }

        /* Creature vue chez nous (acteur DungeonRotateTag* local). */
        struct Local {
            std::uint32_t m_Hash = 0;
            int m_Beast = -1;          /* indice dans Beasts, -1 si pas de drapeaux d'etat connus */
            int m_Mask = -1;           /* nos drapeaux d'etat (fil du jeu, OnFrame) */
            PendingRotation m_Pending {};  /* drapeaux et compteur de tablette (Naboris) a poser, angle atteint */
            std::uintptr_t m_Owner = 0;  /* acteur van dit bezoek : een andere acteur = het Beest opnieuw betreden */
            char m_Stage[64] = {};       /* kaart van dit bezoek */
            bool m_Left = false;         /* sindsdien een andere kaart gezien */
            float m_MineAngle = 0;       /* laatste hoek die het lokale spel zelf gaf (geldig als m_Mine) */
            std::uintptr_t m_Action = 0; /* nouvelle action (entree dans la Creature, attente <-> rotation) : on repart de son angle */
            bool m_Seen = false;
            float m_LastSeen = 0;      /* angle a la fin du dernier appel (apres notre ecriture eventuelle) */
            bool m_Mine = false;       /* angle donne par le jeu local (pas recu) : on le renvoie */
            int m_OwnMove = 0;
            int m_SinceOwn = PriorityGrace;
            std::uint64_t m_IgnoreUntil = 0; /* image jusqu'a laquelle un joueur de plus grand numero est ignore */
            int m_Cooldown = 0;
            float m_LastSent = 1000.0f;
            std::uint32_t m_Applied = 0;
            std::uint64_t m_Use = 0;
            std::uint64_t m_CallMs = 0;  /* tijd van de vorige aanroep (inhaalslag bij weinig beelden per seconde) */
        };
        /* Derniere cible recue par Creature (separee : des hachages inconnus ne prennent pas la place des locales). */
        struct Target {
            std::uint32_t m_Hash = 0;
            float m_Angle = 0;
            int m_From = 0;
            int m_Mask = -1;
            bool m_Valid = false;
            std::uint64_t m_Stamp = 0;
            std::uint64_t m_ChangedAt = 0; /* beeld waarop deze hoek nieuw was (geen herhaling) */
        };
        constexpr int MaxLocals = 16, MaxTargets = 24; /* Vah Naboris : plusieurs parties DungeonRotateTagRemainsElec */
        Local s_Locals[MaxLocals];
        Target s_Targets[MaxTargets];
        std::uint64_t s_Clock = 0;
        /* Atomique : incremente par OnFrame avant le verrou, lu par DrainIncoming depuis le fil d'OnCalc (relecture Codex). */
        std::atomic<std::uint64_t> s_Frames { 0 };
        std::atomic_flag s_Lock = ATOMIC_FLAG_INIT;
        /* Classement des acteurs proprietaires deja vus (plusieurs etiquettes alternent dans Vah Ruta et Vah
           Naboris : sans cache, chaque changement relisait et journalisait le nom ; essai rw1 : 200 lignes en
           quelques secondes, le reste du journal du module perdu). */
        struct Owner {
            std::uintptr_t m_Actor = 0;
            std::uint32_t m_Hash = 0;  /* adresse reutilisee par un autre acteur (changement de carte) : on reclasse */
            bool m_Ok = false;
            int m_Beast = -1;
            bool m_Hydraulic = false;
        };
        constexpr int MaxOwners = 32;
        Owner s_Owners[MaxOwners];
        int s_OwnerNext = 0;
        bool s_LastOwnerOk = false;
        int s_LastBeast = -1;
        std::uint32_t s_Logs = 0;

        std::uintptr_t Base() { return exl::util::GetMainModuleInfo().m_Total.m_Start; }

        /* Slurf van Vah Ruta : hoek die wij volgend bereikt hebben, NAN als er niets gelijk te zetten is. */
        constexpr std::uint32_t WaterHash = 0x79030d33;
        std::atomic<float> s_WaterReached { NAN };

        /* Vah Medoh en Vah Rudania : hoek waarop wij volgend staan (ook onderweg), NAN na een eigen beweging. */
        constexpr std::uint32_t WindHash = 0xbb50a14c, FireHash = 0x516353cc;
        std::atomic<float> s_AppReached[2] = { NAN, NAN };

        void SetAppReached(std::uint32_t hash, float angle) {
            if (hash == WindHash || hash == FireHash)
                s_AppReached[hash == FireHash].store(angle);
        }

        /* Echte hoek van de vloer met twee etiketten : de rustende actie van het andere etiket houdt een oude hoek. */
        float s_FloorAngle = NAN;

        struct Wheel {
            std::uint32_t m_Hash = 0;
            std::uintptr_t m_Action = 0;
            coop::session::SpatialScope m_Scope;
            std::uint64_t m_LastCalc = 0;
            std::uint64_t m_LastSent = 0;
            float m_LastAngle = 0;
            WheelPhase m_Remote;
        };
        Wheel s_Wheels[8];

        void ReadWheelPhases() {
            WheelPhase phase;
            while (g_WheelIncoming.Pop(phase)) {
                for (auto& wheel : s_Wheels) {
                    /* Met meer spelers leidt een ; wie er na hem komt stuurt soms ook nog even. */
                    if (wheel.m_Hash == phase.m_Hash && phase.m_Scope.Matches(wheel.m_Scope)
                        && (wheel.m_Remote.m_From == 0 || phase.m_From <= wheel.m_Remote.m_From
                            || phase.m_TimeMs - wheel.m_Remote.m_TimeMs > WheelLifetimeMs))
                        wheel.m_Remote = phase;
                }
            }
        }

        void FollowHydraulicWheel(std::uintptr_t action, std::uint32_t hash, float* anglePtr) {
            if (!coop::game::IsWorldReady())
                return;
            const auto stage = coop::game::ReadLoadedStage();
            const auto scope = coop::players::WorldScope(stage);
            const int peer = coop::players::LowestHere(coop::session::g_Remote.Id(), stage.m_Key, coop::clock::NowMs());
            if (scope.m_PeerTrack == 0 || peer <= 0)
                return;
            const int local = coop::session::g_LocalId;
            if (local <= 0 || local == peer)
                return;

            const auto now = coop::clock::NowMs();
            Wheel* wheel = &s_Wheels[0];
            for (auto& entry : s_Wheels) {
                if (entry.m_Hash == hash) {
                    wheel = &entry;
                    break;
                }
                if (entry.m_LastCalc < wheel->m_LastCalc)
                    wheel = &entry;
            }
            if (wheel->m_Hash != hash || !wheel->m_Scope.Matches(scope)) {
                *wheel = {};
                wheel->m_Hash = hash;
                wheel->m_Scope = scope;
            }
            if (wheel->m_Action != action) {
                wheel->m_Action = action;
                wheel->m_LastSent = 0;
            }
            const auto elapsed = now - wheel->m_LastCalc;
            wheel->m_LastCalc = now;
            const float angle = *anglePtr;

            // Une source par roue. Les deux moteurs continuent de calculer le débit,
            // la vitesse et l'arrêt. Le message transmet seulement la phase mesurée.
            if (local < peer) {
                const auto sinceSent = now - wheel->m_LastSent;
                if (sinceSent >= 100) {
                    const float rate = wheel->m_LastSent != 0 && sinceSent <= WheelLifetimeMs
                        ? AngleDiff(angle, wheel->m_LastAngle) * 1000.0f / sinceSent : 0.0f;
                    if (g_WheelOutgoing.Push({scope, now, hash, AngleDiff(angle, 0.0f),
                            std::clamp(rate, -MaxWheelSpeed, MaxWheelSpeed), local})) {
                        wheel->m_LastAngle = angle;
                        wheel->m_LastSent = now;
                    }
                }
                return;
            }

            const auto& phase = wheel->m_Remote;
            if (phase.m_From != peer || !phase.m_Scope.Matches(scope) || now - phase.m_TimeMs > WheelLifetimeMs)
                return;
            const float flight = std::min<std::uint64_t>(now - phase.m_TimeMs, 100) * 0.001f;
            const float diff = AngleDiff(phase.m_Angle + phase.m_Velocity * flight, angle);
            if (std::fabs(diff) <= Epsilon)
                return;
            const float maxStep = std::min<std::uint64_t>(elapsed, 50) * 0.0009f;
            if (maxStep == 0.0f)
                return;
            const float step = std::clamp(diff, -maxStep, maxStep);
            const float next = angle + step;
            const float* axis = reinterpret_cast<const float*>(action + Action_Axis);
            const float rotation[3] = {axis[0] * next, axis[1] * next, axis[2] * next};
            if (!std::isfinite(rotation[0]) || !std::isfinite(rotation[1]) || !std::isfinite(rotation[2]))
                return;
            *anglePtr = next;
            using Apply = void (*)(std::uintptr_t, const float*, bool);
            reinterpret_cast<Apply>(Base() + ApplyRotation)(action, rotation, step < 0.0f);
        }

        Local* FindLocal(std::uint32_t hash, bool create) {
            Local* oldest = &s_Locals[0];
            for (Local& e : s_Locals) {
                if (e.m_Hash == hash)
                    return &e;
                if (e.m_Use < oldest->m_Use)
                    oldest = &e;
            }
            if (!create)
                return nullptr;
            *oldest = Local {};
            oldest->m_Hash = hash;
            return oldest;
        }

        Target* FindTarget(std::uint32_t hash, bool create) {
            Target* oldest = &s_Targets[0];
            for (Target& t : s_Targets) {
                if (t.m_Hash == hash)
                    return &t;
                if (t.m_Stamp < oldest->m_Stamp)
                    oldest = &t;
            }
            if (!create)
                return nullptr;
            *oldest = Target {};
            oldest->m_Hash = hash;
            return oldest;
        }

        void Log(const char* what, std::uint32_t hash, float a, float b) {
            if (s_Logs++ < 200)
                Logging.Log("[botw-coop] rotatie : %s %08x %.2f -> %.2f graden", what, hash, static_cast<double>(a * 57.29578f),
                    static_cast<double>(b * 57.29578f));
        }

        void Push(Local& e, float angle, const char* why) {
            if (g_Outgoing.Push({ e.m_Hash, angle, 0, e.m_Mask })) {
                e.m_LastSent = angle;
                if (why != nullptr)
                    Log(why, e.m_Hash, angle, angle);
            }
        }

        /*
         * Angles recus -> derniere cible par Creature. Arbitrage (deux joueurs qui inclinent en meme temps) :
         * pendant notre mouvement et peu apres, le joueur de plus petit numero a priorite ; l'angle d'un joueur
         * de plus grand numero est alors ignore (relecture Codex 2026-11-17 : sinon chacun prenait l'angle de
         * l'autre et les deux Creatures finissaient inversees). Chaque message ignore prolonge la priorite de
         * PriorityGrace images : elle tient tant que l'autre tourne encore (2e relecture Codex : un mouvement
         * concurrent plus long que le notre faisait expirer la priorite avant sa fin). L'autre, une fois arrete,
         * rejoint notre angle (recu pendant son mouvement, et renvoye toutes les ResendEvery images).
         */
        void DrainIncoming() {
            Msg in;
            while (g_Incoming.Pop(in)) {
                Local* e = FindLocal(in.m_Hash, false);
                /* Onze eigen hoek, door de server bewaard (STATE na een herverbinding) : de onze is minstens zo nieuw. */
                if (e != nullptr && e->m_Mine && in.m_From == coop::session::g_LocalId)
                    continue;
                const std::uint32_t twinHash = TwinOf(in.m_Hash);
                Local* twin = twinHash != 0 ? FindLocal(twinHash, false) : nullptr;
                const auto isBusy = [](const Local* l) {
                    return l != nullptr && (l->m_OwnMove > 0 || l->m_SinceOwn < PriorityGrace || s_Frames < l->m_IgnoreUntil);
                };
                Local* mover = isBusy(e) ? e : isBusy(twin) ? twin : nullptr;
                const bool busy = mover != nullptr;
                if (busy && in.m_From > coop::session::g_LocalId) {
                    mover->m_IgnoreUntil = s_Frames + PriorityGrace;
                    static int s_IgnoreLogs = 0;
                    if (s_IgnoreLogs++ < 20)
                        Log("angle recu ignore (nous avons la priorite)", in.m_Hash, mover->m_LastSeen, in.m_Angle);
                    continue;
                }
                /*
                 * Renvoi (ResendEvery) pendant notre mouvement : meme angle que le dernier recu du meme joueur. Ce
                 * n'est pas un nouveau mouvement de sa part, juste son ancien angle ; le prendre pour cible nous
                 * ramenait a cet angle apres notre commande (essai rf6 : J2 ramene a 90 par un renvoi de J1 parti
                 * avant que J1 suive, fin J1 0 / J2 90, plus aucun renvoi). La cible garde son angle quand notre
                 * mouvement l'invalide, d'ou la comparaison.
                 */
                if (busy) {
                    Target* last = FindTarget(in.m_Hash, false);
                    if (last != nullptr && last->m_From == in.m_From && std::fabs(AngleDiff(last->m_Angle, in.m_Angle)) <= Epsilon) {
                        /* Meme angle mais drapeaux d'etat plus recents (releves toutes les 15 images, apres l'angle) :
                           on garde les nouveaux drapeaux, sans revalider la cible (relecture Codex). */
                        if (in.m_Mask >= 0)
                            last->m_Mask = in.m_Mask;
                        static int s_ResendLogs = 0;
                        if (s_ResendLogs++ < 20)
                            Log("renvoi d'un ancien angle ignore (notre mouvement est plus recent)", in.m_Hash, mover->m_LastSeen, in.m_Angle);
                        continue;
                    }
                }
                /* Le partenaire a donne un angle plus recent que le notre : nous ne le renvoyons plus (sinon, hors
                   de la Creature, nous continuions a renvoyer notre ancien angle). */
                if (e != nullptr && e->m_OwnMove == 0) {
                    e->m_Mine = false;
                    /* Nieuw doel voor de vlaggen gezet zijn (elke 15 beelden) : de oude vervallen (upstream 6a75deb). */
                    e->m_Pending.OnTarget(std::fabs(AngleDiff(in.m_Angle, e->m_LastSeen)) <= Epsilon, in.m_Mask);
                }
                if (twinHash != 0) {
                    /* Zelfde vloer : alleen de nieuwste hoek van de twee etiketten telt. */
                    if (twin != nullptr && twin->m_OwnMove == 0)
                        twin->m_Mine = false;
                    if (Target* other = FindTarget(twinHash, false))
                        other->m_Valid = false;
                }
                Target* t = FindTarget(in.m_Hash, true);
                if (t->m_From != in.m_From || std::fabs(AngleDiff(t->m_Angle, in.m_Angle)) > Epsilon)
                    t->m_ChangedAt = s_Frames;
                t->m_Angle = in.m_Angle;
                t->m_From = in.m_From;
                t->m_Mask = in.m_Mask;
                t->m_Valid = true;
                t->m_Stamp = ++s_Clock;
            }
        }

        /*
         * Het Beest opnieuw betreden : het spel zet het in zijn beginstand. Die stand is geen beweging van ons en gaat
         * dus niet naar de partner ; was de laatste hoek van ons, dan draaien wij daar zelf naar terug.
         */
        void StartVisit(Local& e, std::uintptr_t owner) {
            const bool again = e.m_Owner != 0;
            e.m_Owner = owner;
            e.m_Left = false;
            coop::game::ReadStageKey(e.m_Stage); /* leeg tijdens het laden : OnFrame vult hem aan */
            if (!again)
                return;
            if (e.m_Mine && coop::session::g_Remote.IsActive()) {
                Target* t = FindTarget(e.m_Hash, true);
                t->m_Angle = e.m_MineAngle;
                t->m_From = coop::session::g_LocalId;
                t->m_Mask = -1;
                t->m_Valid = true;
                t->m_Stamp = ++s_Clock;
                Log("Beest opnieuw betreden, terug naar onze laatste hoek", e.m_Hash, e.m_MineAngle, e.m_MineAngle);
            }
            e.m_Mine = false;
            e.m_Seen = false;
            e.m_OwnMove = 0;
            e.m_SinceOwn = PriorityGrace;
            e.m_Cooldown = 0;
            e.m_LastSent = 1000.0f;
            e.m_Pending = {};
            e.m_Applied = 0;
            if (e.m_Hash == WaterHash)
                s_WaterReached.store(NAN);
            SetAppReached(e.m_Hash, NAN);
        }

        void OnCalc(std::uintptr_t action) {
            if (!coop::config::g_BeastRotate || action == 0 || !coop::game::CanReadMemory(action, Action_Angle + 4))
                return;
            const auto owner = *reinterpret_cast<const std::uintptr_t*>(action + Action_Owner);
            if (owner == 0 || !coop::game::CanReadMemory(owner + Actor_HashId, 4))
                return;
            const std::uint32_t ownerHash = *reinterpret_cast<const std::uint32_t*>(owner + Actor_HashId);
            const Owner* known = nullptr;
            for (const Owner& o : s_Owners)
                if (o.m_Actor == owner && o.m_Hash == ownerHash)
                    known = &o;
            if (known == nullptr) {
                const char* name = coop::game::GetActorName(owner);
                /* Nom pas encore lisible (debut de partie) : on ne retient pas de refus, on reessaiera. */
                if (name == nullptr || name[0] == '\0')
                    return;
                Owner o;
                o.m_Actor = owner;
                o.m_Hash = ownerHash;
                constexpr char HydraulicPrefix[] = "DungeonRotateTagWaterChemical";
                o.m_Hydraulic = std::strncmp(name, HydraulicPrefix, sizeof(HydraulicPrefix) - 1) == 0;
                /* Parties commandees par l'appli de la tablette. Les roues hydrauliques
                   utilisent leur propre suivi de phase. */
                o.m_Ok = std::strncmp(name, "DungeonRotateTagRemains", 23) == 0;
                /* Creatures verifiees seulement : Vah Medoh (rt6 a rt9), Vah Ruta (rw1), Vah Rudania (rf5, avec la
                   repose apres chute, Beast::m_Safe ; NOTES 5.86).
                   Vah Naboris (rn5 a rn6 ; avant, l'outil d'essai n'y entrait pas : nom de carte coupe dans
                   ChangeStage, NOTES 5.85). */
#ifndef COOP_TEST_ROT_ALL /* OUTIL DE TEST : toutes les Creatures */
                if (o.m_Ok && std::strstr(name, "RemainsWind") == nullptr && std::strstr(name, "RemainsWater") == nullptr
                    && std::strstr(name, "RemainsFire") == nullptr && std::strstr(name, "RemainsElec") == nullptr)
                    o.m_Ok = false;
#endif
                o.m_Beast = o.m_Ok ? BeastOf(name, ownerHash) : -1;
                if (IsContinue(ownerHash) && std::strcmp(name, "DungeonRotateTagContinue") == 0)
                    o.m_Ok = true;
                s_Owners[s_OwnerNext] = o;
                known = &s_Owners[s_OwnerNext];
                s_OwnerNext = (s_OwnerNext + 1) % MaxOwners;
                static int s_OwnerLogs = 0;
                if (s_OwnerLogs++ < 40)
                    Logging.Log("[botw-coop] rotatie : actie %lx van %s (HashId %08x) %s", action, name,
                        ownerHash, o.m_Hydraulic ? "hydraulique" : o.m_Ok ? "gevolgd" : "genegeerd");
            }
            s_LastOwnerOk = known->m_Ok;
            s_LastBeast = known->m_Beast;
            if (!s_LastOwnerOk && !known->m_Hydraulic)
                return;
            const std::uint32_t hash = ownerHash;
            float* anglePtr = reinterpret_cast<float*>(action + Action_Angle);
            float angle = *anglePtr;
            if (hash == 0 || !std::isfinite(angle))
                return;
            if (known->m_Hydraulic) {
                FollowHydraulicWheel(action, hash, anglePtr);
                return;
            }

            DrainIncoming();
            Local* e = FindLocal(hash, true);
            e->m_Use = ++s_Clock;
            e->m_Beast = s_LastBeast;
            if (e->m_Owner != owner || e->m_Left)
                StartVisit(*e, owner);
            if (e->m_Action != action) {
                e->m_Action = action;
                e->m_Seen = false;
            }
            if (!e->m_Seen) {
                e->m_Seen = true;
                e->m_LastSeen = angle;
                if (TwinOf(hash) != 0)
                    s_FloorAngle = angle; /* net door het spel uit de echte stand gelezen */
            }
            const std::uint64_t nowMs = coop::clock::NowMs();
            const std::uint64_t sinceCall = e->m_CallMs != 0 ? nowMs - e->m_CallMs : 0;
            e->m_CallMs = nowMs;
            const bool isContinue = IsContinue(hash);
            const std::uint32_t twinHash = TwinOf(hash);
            if (twinHash != 0 && std::isfinite(s_FloorAngle) && std::fabs(angle - e->m_LastSeen) <= 0.00001f
                && std::fabs(AngleDiff(s_FloorAngle, angle)) > 0.00001f)
                *anglePtr = angle = e->m_LastSeen = s_FloorAngle;

            /* Le jeu local a fait bouger la Creature depuis l'appel precedent (pas nous) : on donne l'angle. */
            if (std::fabs(angle - e->m_LastSeen) > 0.00001f) {
                if (twinHash != 0)
                    s_FloorAngle = angle;
                if (isContinue && e->m_OwnMove == 0) {
                    /* De slinger van de partner werkt ook hier door : het spel mag zijn stap afmaken, daarna volgen wij. */
                    const Target* t = FindTarget(hash, false);
                    if (t != nullptr && t->m_Valid && t->m_From != coop::session::g_LocalId && s_Frames - t->m_ChangedAt < EchoFrames) {
                        e->m_LastSeen = angle;
                        return;
                    }
                }
                if (e->m_OwnMove == 0) {
                    Log("mouvement local", hash, e->m_LastSeen, angle);
#ifdef COOP_TEST_LOG_ROTTAG
                    Log("cible de l'action (+0xd8) au debut du mouvement", hash, angle, ReadTarget(action));
#endif
                    /* Une cible recue avant notre mouvement ne vaut plus. */
                    if (Target* t = FindTarget(hash, false))
                        t->m_Valid = false;
                }
                e->m_OwnMove = OwnMoveHold;
                e->m_SinceOwn = 0;
                e->m_Mine = true;
                if (twinHash != 0) {
                    if (Local* twin = FindLocal(twinHash, false))
                        twin->m_Mine = false;
                    if (Target* t = FindTarget(twinHash, false))
                        t->m_Valid = false;
                }
                if (hash == WaterHash)
                    s_WaterReached.store(NAN);
                SetAppReached(hash, NAN);
                e->m_Pending = {}; /* notre commande fixe elle-meme les drapeaux et le compteur de tablette */
            }
            e->m_LastSeen = angle;
            if (e->m_Cooldown > 0)
                e->m_Cooldown--;

            const bool live = coop::session::g_Remote.IsActive();
            if (e->m_OwnMove > 0) {
                e->m_OwnMove--;
                e->m_MineAngle = angle;
                if (live && e->m_Cooldown == 0 && (std::fabs(angle - e->m_LastSent) > Epsilon || e->m_OwnMove == 0)) {
                    Push(*e, angle, e->m_OwnMove == 0 ? "eindhoek verzonden" : "hoek verzonden");
#ifdef COOP_TEST_LOG_ROTTAG
                    if (e->m_OwnMove == 0)
                        Log("cible de l'action (+0xd8) a la fin du mouvement", hash, angle, ReadTarget(action));
#endif
                    e->m_Cooldown = SendCooldown;
                }
                return;
            }
            if (e->m_SinceOwn < PriorityGrace)
                e->m_SinceOwn++;

            /* Angle recu different : on le rejoint par petits pas, avec la fonction du jeu. */
            Target* t = FindTarget(hash, false);
            if (t == nullptr || !t->m_Valid)
                return;
            if (std::fabs(AngleDiff(t->m_Angle, angle)) <= Epsilon) {
                if (hash == WaterHash)
                    s_WaterReached.store(t->m_Angle);
                SetAppReached(hash, t->m_Angle);
                /* Terug naar onze eigen hoek na een nieuw bezoek : het spel zette de vlaggen op de beginstand. */
                if (t->m_Mask < 0 && t->m_From == coop::session::g_LocalId && e->m_Beast >= 0)
                    t->m_Mask = MaskOf(e->m_Beast, t->m_Angle);
                /* Angle deja atteint : drapeaux d'etat de l'emetteur a poser s'ils different des notres. */
                if (t->m_Mask >= 0 && e->m_Mask >= 0 && t->m_Mask != e->m_Mask)
                    e->m_Pending.mask = t->m_Mask;
                return;
            }
            if (!coop::game::IsWorldReady() || !coop::game::CanReadMemory(action + Action_Axis, 12))
                return;
            const float diff = AngleDiff(t->m_Angle, angle);
            float maxStep = MaxStep;
            const bool gameSpeed = isContinue || (e->m_Beast >= 0 && Beasts[e->m_Beast].m_GameSpeed);
            if (gameSpeed && coop::game::CanReadMemory(action + Action_Speed, 4)) {
                const float sp = std::fabs(*reinterpret_cast<const float*>(action + Action_Speed));
                if (std::isfinite(sp) && sp > maxStep)
                    maxStep = sp < MaxStepCap ? sp : MaxStepCap;
            }
            /* Het spel telt per 1/30 seconde ; onder 30 beelden per seconde zouden wij anders achterlopen. */
            maxStep *= std::clamp(static_cast<float>(sinceCall) / 33.3f, 1.0f, 1.5f);
            const float step = diff > maxStep ? maxStep : (diff < -maxStep ? -maxStep : diff);
            if (e->m_Beast >= 0 && Beasts[e->m_Beast].m_SafeCount > 0) {
                s_RescueBeast.store(e->m_Beast);
                s_RescueOwner.store(owner);
                s_RescueOwnerHash.store(hash);
                s_RescueUntilMs.store(coop::clock::NowMs() + RescueWindowMs);
            }
            /* Cible atteinte : on prend sa valeur exacte (meme ecriture que le jeu de l'emetteur, ex. 180 et non -180). */
            const float next = std::fabs(diff - step) <= Epsilon ? t->m_Angle : angle + step;
            const float* axis = reinterpret_cast<const float*>(action + Action_Axis);
            const float r[3] = { axis[0] * next, axis[1] * next, axis[2] * next };
            if (!std::isfinite(r[0]) || !std::isfinite(r[1]) || !std::isfinite(r[2]))
                return;
            if (e->m_Applied == 0) {
                Log("angle recu, rattrapage", hash, angle, t->m_Angle);
                if (gameSpeed && s_Logs < 200)
                    Logging.Log("[botw-coop] rotatie : geen inhaalslag %.3f graad per aanroep", static_cast<double>(maxStep * 57.29578f));
            }
            *anglePtr = next;
            using Apply = void (*)(std::uintptr_t, const float*, bool);
            reinterpret_cast<Apply>(Base() + ApplyRotation)(action, r, step < 0.0f);
            e->m_LastSeen = next;
            if (twinHash != 0)
                s_FloorAngle = next;
            SetAppReached(hash, next);
            e->m_Mine = false;
            e->m_Applied++;
            if (std::fabs(AngleDiff(t->m_Angle, next)) <= Epsilon) {
                Log("angle rejoint", hash, next, t->m_Angle);
                /* Naboris : sur un quart de tour exact (fin de commande de l'emetteur ; les angles intermediaires
                   du flux n'en sont pas), compteur de tablette correspondant : k quarts -> q = (-k) mod 4. */
                if (e->m_Beast >= 0 && Beasts[e->m_Beast].m_Part >= 0) {
                    const float quarter = 1.57079633f;
                    const float k = std::nearbyint(t->m_Angle / quarter);
                    if (std::fabs(t->m_Angle - k * quarter) < 0.01f) {
                        const int ki = static_cast<int>(k);
                        e->m_Pending.quarter = ((-ki) % 4 + 4) % 4;
                    }
                }
                e->m_Applied = 0;
            }
        }

        /* Fil du jeu, chaque image : repose apres chute chez celui qui suit (voir RescueWindowMs). */
        void Rescue() {
            static bool s_Armed = false;          /* Demo048_0 vu, saut de retour attendu */
            static bool s_Jumped = false;         /* saut vu, pose a faire (reessayee tant que le monde n'est pas pret) */
            static std::uint64_t s_ArmedMs = 0, s_WatchSinceMs = 0, s_WindowEndMs = 0;
            static float s_ArmedY = 0.0f;         /* hoogte bij Demo048_0 */
            static int s_Count = 0;
            static float s_Prev[3] = {};
            static bool s_HavePrev = false;
            const std::uint64_t now = coop::clock::NowMs();
            const std::uint64_t until = s_RescueUntilMs.load();
            const int bi = s_RescueBeast.load();
            if (until != s_WindowEndMs && now < until && s_WindowEndMs <= now) {
                s_Count = 0; /* nouvelle fenetre */
                s_WatchSinceMs = now;
            }
            s_WindowEndMs = until;
            if (bi < 0 || (now >= until && !s_Armed && !s_Jumped)) {
                s_HavePrev = false;
                return;
            }
            /* Plus dans la Creature qui a ouvert la fenetre (changement de carte) : tout est annule. */
            {
                const std::uintptr_t ow = s_RescueOwner.load();
                const bool here = ow != 0 && coop::game::IsActorListed(ow) && coop::game::CanReadMemory(ow + Actor_HashId, 4)
                                  && *reinterpret_cast<const std::uint32_t*>(ow + Actor_HashId) == s_RescueOwnerHash.load();
                if (!here) {
                    if (s_Armed || s_Jumped)
                        Logging.Log("[botw-coop] rotatie : herplaatsing geannuleerd (niet meer in het Beest van de gevolgde rotatie)");
                    s_Armed = s_Jumped = false;
                    s_RescueUntilMs.store(0);
                    s_HavePrev = false;
                    return;
                }
            }
            coop::game::PlayerState st;
            if (!coop::game::ReadPlayer(st)) {
                s_HavePrev = false;
                return;
            }
            const Beast& b = Beasts[bi];
            if (!s_Armed && !s_Jumped && s_Count < MaxRescues && coop::cutscene::PlayedLocallySinceMs("Demo048_0", s_WatchSinceMs)) {
                s_Armed = true;
                s_ArmedMs = now;
                s_ArmedY = st.m_Pos[1];
                s_WatchSinceMs = now + 1;
                Logging.Log("[botw-coop] rotatie : val (Demo048_0) in %s op (%.2f, %.2f, %.2f), herplaatsing klaargezet", b.m_Suffix,
                    static_cast<double>(st.m_Pos[0]), static_cast<double>(st.m_Pos[1]), static_cast<double>(st.m_Pos[2]));
            }
            if (s_Armed && s_HavePrev) {
                const float dx = st.m_Pos[0] - s_Prev[0], dy = st.m_Pos[1] - s_Prev[1], dz = st.m_Pos[2] - s_Prev[2];
                if (dx * dx + dy * dy + dz * dz > RespawnJump * RespawnJump) {
                    s_Armed = false;
                    s_Jumped = true;
                    Logging.Log("[botw-coop] rotatie : terugkeer naar veilig punt van het spel gezien, (%.2f, %.2f, %.2f) -> (%.2f, %.2f, %.2f)",
                        static_cast<double>(s_Prev[0]), static_cast<double>(s_Prev[1]), static_cast<double>(s_Prev[2]),
                        static_cast<double>(st.m_Pos[0]), static_cast<double>(st.m_Pos[1]), static_cast<double>(st.m_Pos[2]));
                } else if (b.m_SafeCount > 0 && st.m_Pos[1] < s_ArmedY - FallRescue) {
                    s_Armed = false;
                    s_Jumped = true;
                    Logging.Log("[botw-coop] rotatie : %.1f m gevallen in het Beest, op (%.2f, %.2f, %.2f), meteen teruggezet",
                        static_cast<double>(s_ArmedY - st.m_Pos[1]), static_cast<double>(st.m_Pos[0]), static_cast<double>(st.m_Pos[1]),
                        static_cast<double>(st.m_Pos[2]));
                } else if (now - s_ArmedMs > RescueWaitMs) {
                    s_Armed = false;
                    Logging.Log("[botw-coop] rotatie : val zonder terugkeer gezien na %lu ms, herplaatsing opgegeven", RescueWaitMs);
                }
            }
            if (s_Jumped) {
                int best = 0;
                float bestD = 1e30f;
                for (int i = 0; i < b.m_SafeCount; i++) {
                    const float dx = st.m_Pos[0] - b.m_Safe[i][0], dy = st.m_Pos[1] - b.m_Safe[i][1], dz = st.m_Pos[2] - b.m_Safe[i][2];
                    const float d = dx * dx + dy * dy + dz * dz;
                    if (d < bestD) {
                        bestD = d;
                        best = i;
                    }
                }
                if (bestD < 3.0f * 3.0f) {
                    s_Jumped = false; /* le jeu l'a deja remis sur un point sur */
                    Logging.Log("[botw-coop] rotatie : al op een veilig punt, geen herplaatsing");
                } else if (coop::warp::PlaceAt(b.m_Safe[best][0], b.m_Safe[best][1] + 0.5f, b.m_Safe[best][2], "repose apres chute")) {
                    s_Jumped = false;
                    s_Count++;
                    s_HavePrev = false; /* notre propre saut n'est pas un retour du jeu */
                    return;
                } else if (now - s_ArmedMs > RescueWaitMs) {
                    s_Jumped = false;
                    Logging.Log("[botw-coop] rotatie : herplaatsing onmogelijk (wereld niet klaar), opgegeven");
                }
            }
            std::memcpy(s_Prev, st.m_Pos, sizeof(s_Prev));
            s_HavePrev = true;
        }

        /*
         * Vah Naboris, memoire de commande de l'IA DungeonRotateTag4ElecApp (relecture Codex, verifie au
         * desassemblage 1.9.0 par Claude) : calc_ a main+0x838de8 (prologue ; seul pointeur vers elle dans une
         * table de fonctions a main+0x1c51e68) ; tambour = *(int*)*(IA+0x38) ; nouvelle demande comparee a
         * IA+0x4c (main+0x838e44, egale -> ignoree) ; IA+0x50 code demande, IA+0x48 cible en degres ; la fonction
         * precedente met +0x48/+0x4c/+0x50 a zero. Chez celui qui suit, +0x4c restait a sa derniere commande
         * locale : une demande vers cette position aurait ete ignoree. Alignes ici, avant le calc_ du jeu, quand
         * OnFrame a pose le compteur de tablette. Codes : compteur 0 -> code 0 (0), 3 -> 1 (90), 2 -> 2 (180),
         * 1 -> 3 (-90 degres).
         */
        constexpr std::uintptr_t ElecAppCalc = 0x838de8;
        std::atomic<int> s_PendingIaCode[3] = { -1, -1, -1 };

        HOOK_DEFINE_TRAMPOLINE(ElecAppCalcHook) {
            static void Callback(std::uintptr_t ia) {
                if (ia != 0 && coop::game::CanReadMemory(ia + 0x38, 8)) {
                    const auto partPtr = *reinterpret_cast<const std::uintptr_t*>(ia + 0x38);
                    if (partPtr != 0 && coop::game::CanReadMemory(partPtr, 4)) {
                        const int part = *reinterpret_cast<const std::int32_t*>(partPtr);
                        if (part >= 0 && part < 3) {
                            const int code = s_PendingIaCode[part].exchange(-1);
                            if (code >= 0 && code <= 3 && coop::game::CanReadMemory(ia + 0x48, 12)) {
                                static const float Degrees[4] = { 0.0f, 90.0f, 180.0f, -90.0f };
                                const int old = *reinterpret_cast<const std::int32_t*>(ia + 0x4c);
                                *reinterpret_cast<float*>(ia + 0x48) = Degrees[code];
                                *reinterpret_cast<std::int32_t*>(ia + 0x4c) = code;
                                *reinterpret_cast<std::int32_t*>(ia + 0x50) = code;
                                Logging.Log("[botw-coop] rotatie : AI van Naboris, trommel %d : laatste commando %d -> %d", part, old, code);
                            }
                        }
                    }
                }
                Orig(ia);
            }
        };

        /*
         * Vah Ruta, IA DungeonRotateTag4WaterApp (main 1.9.0, gelezen in de disassembly) : calc_ op main+0x839a74 (enige
         * verwijzing : functietabel main+0x1c52120). Hij doet alleen iets als de tablet opdracht 0x17 klaarzet
         * (*(main+0x1e328d8)+0xc4, eenmalig gelezen door main+0xe7f010) en de gekozen stand UI+0xb74 anders is dan de
         * laatst verwerkte stand IA+0xa0. Stand 0..9 -> parameter Lv0..Lv9 (radialen), wijzers op IA+0x38 + 8*stand
         * (sprongtabel main+0x16d7a3e). De actie kan de hoek omkeren (main+0x631e90 : -TargetRad), vandaar beide tekens.
         * Wie volgt, hield zijn oude stand : een opdracht naar die stand deed niets. Hier gelijkgezet voor calc_.
         */
        constexpr std::uintptr_t WaterAppCalc = 0x839a74;
        constexpr std::uintptr_t WaterIa_Level0 = 0x38, WaterIa_Done = 0xa0;
        constexpr float WaterTolerance = 0.002f;  /* ~0,1 graad */
        constexpr int WaterOwnHold = 90;          /* aanroepen na een eigen opdracht zonder gelijkzetten */
        constexpr int WaterDifferWait = 30;       /* stand gekozen maar opdracht nog niet klaargezet */

        int WaterLevelOf(std::uintptr_t ia, float angle) {
            int best = -1;
            float bestDiff = WaterTolerance;
            for (int i = 0; i < 10; i++) {
                const auto level = *reinterpret_cast<const std::uintptr_t*>(ia + WaterIa_Level0 + 8 * i);
                if (level == 0 || !coop::game::CanReadMemory(level, 4))
                    return -1;
                const float rad = *reinterpret_cast<const float*>(level);
                const float diff = std::min(std::fabs(rad - angle), std::fabs(rad + angle));
                if (diff < bestDiff) {
                    bestDiff = diff;
                    best = i;
                }
            }
            return best;
        }

        void AlignWater(std::uintptr_t ia) {
            static int s_Differ = 0;
            const float reached = s_WaterReached.load();
            if (!std::isfinite(reached))
                return;
            constexpr std::uintptr_t UiPtr = 0x1e17020, UiTrunk = 0xb74, CommandPtr = 0x1e328d8, CommandId = 0xc4;
            constexpr int TrunkCommand = 0x17;
            if (!coop::game::CanReadMemory(Base() + UiPtr, 8) || !coop::game::CanReadMemory(Base() + CommandPtr, 8))
                return;
            const auto ui = *reinterpret_cast<const std::uintptr_t*>(Base() + UiPtr);
            const auto command = *reinterpret_cast<const std::uintptr_t*>(Base() + CommandPtr);
            if (ui == 0 || command == 0 || !coop::game::CanReadMemory(ui + UiTrunk, 4)
                || !coop::game::CanReadMemory(command + CommandId, 4))
                return;
            if (*reinterpret_cast<const volatile std::int32_t*>(command + CommandId) == TrunkCommand)
                return; /* eigen opdracht wacht : die gaat voor */
            const int level = WaterLevelOf(ia, reached);
            if (level < 0)
                return; /* tussenhoek van een beweging die nog loopt */
            auto* chosen = reinterpret_cast<std::int32_t*>(ui + UiTrunk);
            auto* done = reinterpret_cast<std::int32_t*>(ia + WaterIa_Done);
            std::int32_t old = __atomic_load_n(chosen, __ATOMIC_ACQUIRE);
            const std::int32_t oldDone = *done;
            if (old == level && oldDone == level) {
                s_Differ = 0;
                return;
            }
            if (old != oldDone && old >= 0 && old <= 9 && s_Differ++ < WaterDifferWait)
                return;
            s_Differ = 0;
            const std::int32_t before = old;
            if (!__atomic_compare_exchange_n(chosen, &old, level, false, __ATOMIC_ACQ_REL, __ATOMIC_ACQUIRE))
                return;
            *done = level;
            static int s_WaterLogs = 0;
            if (s_WaterLogs++ < 60)
                Logging.Log("[botw-coop] rotatie : AI van Ruta, slurf : stand %d -> %d (tablet %d, hoek %.2f graden)", oldDone, level,
                    before, static_cast<double>(reached * 57.29578f));
        }

        HOOK_DEFINE_TRAMPOLINE(WaterAppCalcHook) {
            static void Callback(std::uintptr_t ia) {
                static int s_Hold = 0;
                if (!coop::config::g_BeastRotate || ia == 0 || !coop::game::CanReadMemory(ia + WaterIa_Level0, WaterIa_Done + 4 - WaterIa_Level0)) {
                    Orig(ia);
                    return;
                }
                if (s_Hold > 0)
                    s_Hold--;
                else
                    AlignWater(ia);
                const std::int32_t before = *reinterpret_cast<const std::int32_t*>(ia + WaterIa_Done);
                Orig(ia);
                const std::int32_t after = *reinterpret_cast<const std::int32_t*>(ia + WaterIa_Done);
                if (after != before) {
                    /* Eigen opdracht aangenomen : niet terugzetten voordat onze beweging gezien is. */
                    s_Hold = WaterOwnHold;
                    static int s_OwnLogs = 0;
                    if (s_OwnLogs++ < 60)
                        Logging.Log("[botw-coop] rotatie : Ruta, slurf : eigen opdracht %d -> %d aangenomen", before, after);
                }
            }
        };

        /*
         * Vah Medoh en Vah Rudania, IA DungeonRotateTag4WindApp / ...FireApp (main 1.9.0, gelezen in de disassembly) :
         * hun calc_ (main+0x839e7c en main+0x839528) springt naar main+0x83a214. Na een opdracht van de tablet zet die de
         * gekozen code in IA+0x44 en de doelhoek (graden) in IA+0x40 ; is de code gelijk aan de laatst uitgevoerde
         * (IA+0x48, vergelijking main+0x83973c), dan gebeurt er niets. Codes : 0 = recht ; Medoh 1 = +TiltAngle,
         * 2 = -TiltAngle ; Rudania 2 = +TiltAngle (wijzer op IA+0x38, graden). Wie volgt, hield de oude code : zijn eerste
         * opdracht terug naar zijn eigen laatste stand werd genegeerd. Hier gelijkgezet ; onderweg -1 (elke opdracht telt).
         */
        constexpr std::uintptr_t AppCalc = 0x83a214, WindAppVtable = 0x1c52140, FireAppVtable = 0x1c51e88;
        constexpr std::uintptr_t AppIa_Tilt = 0x38, AppIa_Degrees = 0x40, AppIa_Asked = 0x44, AppIa_Done = 0x48;
        constexpr int AppOwnHold = 90;            /* aanroepen na een eigen opdracht zonder gelijkzetten */

        void AlignApp(std::uintptr_t ia, int which) {
            const float reached = s_AppReached[which].load();
            if (!std::isfinite(reached))
                return;
            const auto tiltPtr = *reinterpret_cast<const std::uintptr_t*>(ia + AppIa_Tilt);
            if (tiltPtr == 0 || !coop::game::CanReadMemory(tiltPtr, 4))
                return;
            const float tilt = *reinterpret_cast<const float*>(tiltPtr);
            const float rad = tilt * 3.14159265f / 180.0f;
            int code = -1;
            float degrees = 0.0f;
            if (std::fabs(AngleDiff(reached, 0.0f)) < WaterTolerance / 2) {
                code = 0;
            } else if (std::fabs(AngleDiff(reached, rad)) < WaterTolerance / 2) {
                code = which == 0 ? 1 : 2;
                degrees = tilt;
            } else if (which == 0 && std::fabs(AngleDiff(reached, -rad)) < WaterTolerance / 2) {
                code = 2;
                degrees = -tilt;
            }
            auto* done = reinterpret_cast<std::int32_t*>(ia + AppIa_Done);
            const std::int32_t old = *done;
            if (old == code)
                return;
            *done = code;
            if (code < 0)
                return;
            *reinterpret_cast<float*>(ia + AppIa_Degrees) = degrees;
            *reinterpret_cast<std::int32_t*>(ia + AppIa_Asked) = code;
            static int s_AppLogs = 0;
            if (s_AppLogs++ < 60)
                Logging.Log("[botw-coop] rotatie : AI van %s : laatste stand gelijkgezet op %d (hoek %.2f graden)",
                    which == 0 ? "Medoh" : "Rudania", code, static_cast<double>(reached * 57.29578f));
        }

        HOOK_DEFINE_TRAMPOLINE(AppCalcHook) {
            static void Callback(std::uintptr_t ia) {
                static int s_Hold[2] = {};
                int which = -1;
                if (coop::config::g_BeastRotate && ia != 0 && coop::game::CanReadMemory(ia, AppIa_Done + 4)) {
                    const auto vtable = *reinterpret_cast<const std::uintptr_t*>(ia) - Base();
                    which = vtable == WindAppVtable ? 0 : vtable == FireAppVtable ? 1 : -1;
                }
                if (which < 0) {
                    Orig(ia);
                    return;
                }
                if (s_Hold[which] > 0)
                    s_Hold[which]--;
                else
                    AlignApp(ia, which);
                const std::int32_t before = *reinterpret_cast<const std::int32_t*>(ia + AppIa_Done);
                Orig(ia);
                const std::int32_t after = *reinterpret_cast<const std::int32_t*>(ia + AppIa_Done);
                if (after != before) {
                    /* Eigen opdracht aangenomen : niet terugzetten voordat onze beweging gezien is. */
                    s_Hold[which] = AppOwnHold;
                    static int s_OwnLogs = 0;
                    if (s_OwnLogs++ < 60)
                        Logging.Log("[botw-coop] rotatie : %s : eigen opdracht %d -> %d aangenomen",
                            which == 0 ? "Medoh" : "Rudania", before, after);
                }
            }
        };

        HOOK_DEFINE_TRAMPOLINE(BaseCalcHook) {
            static void Callback(std::uintptr_t action) {
                Orig(action);
                /* Les actions peuvent etre calculees sur plusieurs fils : un seul a la fois ici. */
                if (s_Lock.test_and_set(std::memory_order_acquire))
                    return;
                OnCalc(action);
                s_Lock.clear(std::memory_order_release);
            }
        };
    }

    void Install() {
        BaseCalcHook::InstallAtOffset(BaseCalc);
        ElecAppCalcHook::InstallAtOffset(ElecAppCalc);
        WaterAppCalcHook::InstallAtOffset(WaterAppCalc);
        AppCalcHook::InstallAtOffset(AppCalc);
        Logging.Log("[botw-coop] rotatie van de Goddelijke Beesten : hook geplaatst op main+0x%lx", BaseCalc);
    }

    void OnFrame() {
        s_Frames++;
        if (coop::config::g_BeastRotate)
            Rescue();
        if (s_Lock.test_and_set(std::memory_order_acquire))
            return;
        /* La file recue est videe meme hors de la Creature (sinon elle se remplit et perd l'angle final). */
        DrainIncoming();
        ReadWheelPhases();
        /* Beest verlaten (andere kaart bekend) : het volgende bezoek begint opnieuw, zie StartVisit. */
        char stageKey[64];
        if (coop::game::ReadStageKey(stageKey))
            for (Local& e : s_Locals) {
                if (e.m_Hash == 0 || e.m_Owner == 0 || e.m_Left)
                    continue;
                if (e.m_Stage[0] == '\0')
                    std::memcpy(e.m_Stage, stageKey, sizeof(e.m_Stage));
                else if (std::strcmp(e.m_Stage, stageKey) != 0)
                    e.m_Left = true;
            }
#ifdef COOP_TEST_LOG_ROTTAG
        /* OUTIL DE TEST : moments ou le jeu pose / retire RemainsFire_RotateTo0 et RotateTo90 (chaque image). */
        {
            static int s_PrevTo[2] = { -9, -9 };
            static int s_ToLogs = 0;
            const std::uint32_t to[2] = { 0xe67730e2, 0x6bfb900c };
            for (int i = 0; i < 2; i++) {
                const int q = coop::flags::Query(to[i]);
                const int v = q < 0 ? q : (q & 1);
                if (v != s_PrevTo[i] && s_ToLogs++ < 60)
                    Logging.Log("[botw-coop] test rotatie : vlag %s = %d (frame %lu)", i == 0 ? "RotateTo0" : "RotateTo90", v, s_Frames.load());
                s_PrevTo[i] = v;
            }
        }
#endif
        /* Drapeaux d'etat : lus (pour l'envoi) et poses (recus, angle atteint), dans le fil du jeu comme flags.cpp. */
        if (coop::config::g_BeastRotate && s_Frames % 15 == 0)
            for (Local& e : s_Locals) {
                if (e.m_Hash == 0 || e.m_Beast < 0)
                    continue;
                const Beast& b = Beasts[e.m_Beast];
                if (e.m_Pending.mask >= 0) {
                    int done = 0;
                    for (int i = 0; i < b.m_Count; i++)
                        done += coop::flags::SetLocalState(b.m_Flags[i], (e.m_Pending.mask >> i) & 1) ? 1 : 0;
                    if (s_Logs++ < 200)
                        Logging.Log("[botw-coop] rotatie : statusvlaggen %s overgenomen (masker %x -> %x, %d/%d)", b.m_Suffix, e.m_Mask,
                            e.m_Pending.mask, done, b.m_Count);
                    e.m_Pending.mask = -1;
                }
                /* Naboris : compteur de quarts de tour de la tablette (voir Beast::m_Part), dans le fil du jeu. */
                if (e.m_Pending.quarter >= 0 && (e.m_OwnMove > 0 || e.m_Mine))
                    e.m_Pending.quarter = -1; /* commande locale entre-temps : elle fait foi */
                if (e.m_Pending.quarter >= 0 && b.m_Part >= 0) {
                    constexpr std::uintptr_t UiPtr = 0x1e17020, UiDrumQuarter = 0xd54;
                    const std::uintptr_t uiSlot = Base() + UiPtr;
                    const std::uintptr_t ui = coop::game::CanReadMemory(uiSlot, 8) ? *reinterpret_cast<const std::uintptr_t*>(uiSlot) : 0;
                    const std::uintptr_t q = ui + UiDrumQuarter + 4 * static_cast<std::uintptr_t>(b.m_Part);
                    if (ui != 0 && coop::game::CanReadMemory(q, 4)) {
                        auto* p = reinterpret_cast<std::int32_t*>(q);
                        const std::int32_t old = *p;
                        if (old >= 0 && old <= 3) {
                            *p = e.m_Pending.quarter;
                            static const int CodeOfQuarter[4] = { 0, 3, 2, 1 };
                            s_PendingIaCode[b.m_Part].store(CodeOfQuarter[e.m_Pending.quarter]);
                            if (s_Logs++ < 200)
                                Logging.Log("[botw-coop] rotatie : tablet, trommel %d : kwartslag %d -> %d", b.m_Part, old, e.m_Pending.quarter);
                        } else if (s_Logs++ < 200) {
                            Logging.Log("[botw-coop] rotatie : tablet, trommel %d : onverwachte waarde %d, niet aangepast", b.m_Part, old);
                        }
                    }
                    e.m_Pending.quarter = -1;
                }
                int mask = 0;
                for (int i = 0; i < b.m_Count; i++) {
                    const int q = coop::flags::Query(b.m_Flags[i]);
                    if (q < 0) {
                        mask = -1;
                        break;
                    }
                    mask |= (q & 1) << i;
                }
                e.m_Mask = b.m_Count > 0 ? mask : -1;
            }
        /* Celui qui a donne l'angle le renvoie de temps en temps, meme sorti de la Creature (partenaire qui entre plus tard). */
        if (coop::config::g_BeastRotate && s_Frames % ResendEvery == 0 && coop::session::g_Remote.IsActive())
            for (Local& e : s_Locals)
                if (e.m_Hash != 0 && e.m_Mine && e.m_OwnMove == 0)
                    Push(e, e.m_MineAngle, nullptr); /* niet m_LastSeen : na terugkomst is dat de beginstand */
        s_Lock.clear(std::memory_order_release);
    }

}
