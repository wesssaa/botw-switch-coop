#include "enemy_life.hpp"
#include "rune_share.hpp"
#include "aggro_rules.hpp"
#include "animal_rules.hpp"
#include "encounters.hpp"
#include "enemy_presence.hpp"
#include "night_enemies.hpp"

#include "anim_state.hpp"
#include "beam_rules.hpp"
#include "bombs.hpp"
#include "clock.hpp"
#include "config.hpp"
#include "cutscene.hpp"
#include "game.hpp"
#include "gesture.hpp"
#include "life_rules.hpp"
#include "log_budget.hpp"
#include "loot_rules.hpp"
#include "player_damage.hpp"
#include "presence_rules.hpp"
#include "position_correction.hpp"
#include "puzzle_names.hpp"
#include "session.hpp"
#include "solo_rules.hpp"
#include "weapons.hpp"
#include "wild_horse_rules.hpp"
#include "wild_horses.hpp"
#include "world_pulse.hpp"

#include "lib.hpp"
#include <lib/log/logger_mgr.hpp>

#include <atomic>
#include <cmath>
#include <cstring>

namespace coop::enemy_life {

    namespace {

        /* Essai : -DCOOP_TEST_LOG_ALL_SEQ journalise toutes les sequences d'ennemis (sans plafond). */
#ifdef COOP_TEST_LOG_ALL_SEQ
        constexpr bool LogAllSeq = true;
#else
        constexpr bool LogAllSeq = false;
#endif

        struct Entry {
            std::uint32_t m_Hash = 0;
            int m_LastLife = -1;  /* derniere vie lue chez nous, -1 si l'ennemi n'a pas encore ete vu */
            coop::life_rules::Pending m_Pending; /* vie annoncee par un autre joueur, pas encore appliquee */
            std::uint64_t m_StruckUs = 0; /* laatste klap die onze speler zelf gaf, 0 = nooit (life_rules.hpp) */
            int m_KillFrom = 0;             /* wie leven 0 meldde (loot_rules::Judge) */
            std::uint64_t m_KillAtUs = 0;   /* wanneer, 0 = nooit */
            bool m_NoLoot = false;          /* die dood gaf hier geen buit : kopie meteen weghalen */
            /* Verslagen, hier of bij de partner : tot de bloedmaan voor allebei dood. */
            std::uint64_t m_DeadUs = 0;     /* 0 = leeft */
            std::uint32_t m_DeadId = 0;     /* acteur die hier zelf stierf */
            bool          m_DeadSaved = false; /* uit de opgeslagen stand van de server */
            std::uint64_t m_RemoveAtUs = 0; /* dan de levende kopie weghalen, 0 = nog niet gezien */
            std::uint32_t m_LifeId = 0;     /* acteur waarvan m_LastLife is */
            bool          m_Animal = false; /* animal_rules.hpp ; nooit een gevecht */
            bool          m_InHands = false; /* wild paard : wij staan erbij, dus het volgt de partner even niet */
            bool          m_Released = false; /* dit dier is van onze speler : niet meer delen tot het opnieuw geladen is */
            std::uint32_t m_Blast = 0;      /* laatste ontploffing van de partner die wij hier niet telden (bombs.hpp) */

            /* Position : derniere matrice recue d'un autre joueur, et ce qu'on a envoye. */
            float         m_RemoteMtx[12] = {};
            float         m_RemoteDist = 0;
            int           m_RemoteFrom = 0;
            std::uint64_t m_RemoteAtUs = 0;   /* 0 = jamais recu */
            float         m_SentPos[3] = {};
            float         m_SentRot[9] = {}; /* objets d'enigme : rotation envoyee (relecture Codex, NOTES 6.23) */
            std::uint64_t m_SentAtUs = 0;
            bool          m_Following = false;
            /* NOTES 5.91 : l'autre suit notre copie (son dernier message est un EDST), et quand. */
            bool          m_RemoteFollowing = false;
            std::uint64_t m_RemoteDistAtUs = 0;
            std::uint64_t m_DistSentAtUs = 0;
            /* Bail donne par le serveur (EOWN, NOTES 6.00) : joueur qui fait foi, numero, instant de reception. */
            int           m_LeaseOwner = 0;
            std::uint32_t m_LeaseEpoch = 0;
            std::uint64_t m_LeaseAtUs = 0;
            /* Laatste klap van onze speler en van de partner (0 = nooit), en of deze vijand nu alleen boos is op de partner. */
            std::uint64_t m_OurHitUs = 0;
            std::uint64_t m_FellUs = 0;       /* eigen grote baas : sinds wanneer op leven 0 (alleen voor het logboek) */
            std::uint64_t m_StuckUs = 0, m_SoloSeenUs = 0; /* eigen Molduga : zo lang al op leven 0, en laatst gezien */
            std::uint64_t m_RemoteHitUs = 0;
            bool          m_Harmless = false;

            /* Los voorwerp in de open wereld (puzzle_names::IsLooseWorldObject), zie UpdateLoose. */
            bool           m_Loose = false;       /* hier gezien als los voorwerp */
            bool           m_Claimed = false;     /* wij dragen of verplaatsen het : onze kopie is leidend */
            bool           m_KeepInHands = false; /* leiding verloren terwijl wij het dragen : niet uit de handen trekken */
            bool           m_RemoteClaim = false; /* de ander draagt of verplaatst het (EMTX met afstand 0) */
            bool           m_Unsettled = false;   /* onze kopie moet nog naar de ontvangen plaats */
            bool           m_Reached = false;     /* onze kopie heeft de ontvangen plaats geraakt */
            bool           m_Placed = false;      /* onze kopie ligt goed : hier verplaatst, of op de ontvangen plaats gelegd */
            std::uint64_t  m_RemoteMovedAtUs = 0; /* laatste verandering van de ontvangen plaats */
            std::uint64_t  m_TakenAtUs = 0;       /* overgenomen van een ander die het nog niet had losgelaten */
            std::uint64_t  m_SettledAtUs = 0;     /* ontvangen plaats voor het eerst bereikt */
            std::uint64_t  m_ReleasedAtUs = 0;    /* laatste keer dat het bijsturen stopte */
            std::uint64_t  m_MovedAtUs = 0;       /* laatste eigen beweging */
            std::uint64_t  m_FarAtUs = 0;         /* laatst verder dan PuzzleRadius van onze speler */
            float          m_MoveRef[3] = {};     /* plaats waartegen een eigen beweging gemeten wordt */
            float          m_PlacedMtx[12] = {};  /* m_Placed : zo hoort het te liggen */
            std::uintptr_t m_Actor = 0;
            std::uint64_t  m_SeenFrame = 0;

            /* Animations, par creneau : derniere sequence annoncee par l'autre joueur, et celle rejouee ici. */
            char          m_RemoteSeq[SeqSlots][48] = {};
            std::uint32_t m_RemoteSeqCount[SeqSlots] = {};
            std::uint32_t m_PlayedSeqCount[SeqSlots] = {};
        };

        /*
         * Derniere sequence demarree sur un creneau : ecrite par le crochet des sequences (un fil du jeu
         * pour cet acteur), lue par le fil du jeu qui l'annonce. Verrou par version (impaire = ecriture en
         * cours) et nom range en mots atomiques : pas de lecture d'un nom a moitie reecrit, sans course de
         * donnees au sens du C++ (relecture adversaire Codex, 2026-11-16). Version / 2 = nombre de sequences.
         */
        class SeqBox {
        public:
            static constexpr std::size_t Words = 6; /* 48 octets, comme SeqMsg::m_Name */

            void Write(const char* name) {
                const auto v = m_Ver.load(std::memory_order_relaxed);
                m_Ver.store(v + 1, std::memory_order_relaxed);
                std::atomic_thread_fence(std::memory_order_release);
                char buf[Words * 8] = {};
                for (std::size_t i = 0; i < sizeof(buf) - 1 && name[i] != '\0'; i++)
                    buf[i] = name[i];
                for (std::size_t w = 0; w < Words; w++) {
                    std::uint64_t word;
                    std::memcpy(&word, buf + w * 8, 8);
                    m_Words[w].store(word, std::memory_order_relaxed);
                }
                m_Ver.store(v + 2, std::memory_order_release);
            }

            /* Nombre de sequences ecrites (stable : seulement si aucune ecriture n'est en cours). */
            std::uint32_t Count() const { return m_Ver.load(std::memory_order_acquire) / 2; }

            /* Copie coherente du nom et du nombre ; faux si une ecriture etait en cours (reessayer plus tard). */
            bool Read(char (&out)[Words * 8], std::uint32_t& count) const {
                const auto v1 = m_Ver.load(std::memory_order_acquire);
                if ((v1 & 1u) != 0)
                    return false;
                for (std::size_t w = 0; w < Words; w++) {
                    const std::uint64_t word = m_Words[w].load(std::memory_order_relaxed);
                    std::memcpy(out + w * 8, &word, 8);
                }
                std::atomic_thread_fence(std::memory_order_acquire);
                if (m_Ver.load(std::memory_order_relaxed) != v1)
                    return false;
                out[sizeof(out) - 1] = '\0';
                count = v1 / 2;
                return true;
            }

        private:
            std::atomic<std::uint32_t> m_Ver { 0 };
            std::atomic<std::uint64_t> m_Words[Words] = {};
        };

        /*
         * Ennemis suivis pour les animations : lus par le crochet des sequences (n'importe quel
         * fil), ecrits a chaque image par OnActorPos (fil du jeu). Une case par ennemi actif proche.
         */
        struct Tracked {
            std::atomic<std::uintptr_t> m_List { 0 };      /* ASList de l'acteur (+0x560) */
            std::atomic<std::uint32_t>  m_Hash { 0 };
            std::atomic<bool>           m_Following { false };
            std::atomic<std::uint64_t>  m_SeenFrame { 0 };
            SeqBox                      m_Seq[SeqSlots];   /* sequences demarrees par notre copie (fait foi), par creneau */
            std::atomic<std::uint64_t>  m_HurtFrame { 0 }; /* derniere baisse de vie due a notre joueur */
            std::uint32_t               m_SeqSent[SeqSlots] = {}; /* fil du jeu seulement : nombre deja annonce */
            /* Derniere sequence demandee par notre IA et refusee pendant qu'on suivait (mode 2), par creneau.
               Certaines actions attendent la fin de leur propre sequence : le Fleau du Feu, dont la disparition
               (Warp_Disappear) avait ete refusee chez le suiveur, restait invisible et fige pour de bon, meme apres
               avoir repris la main (essai aim5, 2026-12-07). On la rejoue quand notre copie reprend la main. */
            SeqBox                      m_Blocked[SeqSlots];
            std::uint32_t               m_BlockedPlayed[SeqSlots] = {}; /* fil du jeu seulement */
            /* Laatste reeks die onze AI vroeg terwijl we volgen, geweigerd of niet (bericht EWNT). */
            SeqBox                      m_Want[SeqSlots];
            std::uint32_t               m_WantSent[SeqSlots] = {}; /* fil du jeu seulement */
        };
        constexpr int MaxTracked = 32;
        Tracked s_Tracked[MaxTracked];
        /* Liste de sequences de la copie qu'on fait jouer nous-memes (le crochet la laisse passer). */
        std::atomic<std::uintptr_t> s_ReplayList { 0 };
        std::atomic<std::uint32_t> s_SeqLogs { 0 }, s_SeqBlocked { 0 }, s_SeqHurtPass { 0 };
        /* Numero d'image courant, lisible depuis le crochet. */
        std::atomic<std::uint64_t> s_FrameNow { 0 };
        /*
         * Apres un coup porte par notre joueur a une copie suivie, son IA garde la main ~2 s (60 images) :
         * reactions au coup, chute, mort. Choix, pas une mesure.
         */
        constexpr std::uint64_t HurtPassFrames = 60;

        Tracked* TrackedByHash(std::uint32_t hash) {
            for (auto& t : s_Tracked)
                if (t.m_Hash.load(std::memory_order_relaxed) == hash)
                    return &t;
            return nullptr;
        }
        std::uint64_t s_SeqSent = 0, s_SeqPlayed = 0;

        /* Al even niet meer gezien : verdwenen, slapend of te ver weg. */
        bool Gone(const Tracked& t) {
            const auto now = s_FrameNow.load(std::memory_order_relaxed), seen = t.m_SeenFrame.load(std::memory_order_relaxed);
            return now > seen && now - seen > 30;
        }

        Tracked* TrackedFor(std::uintptr_t list) {
            if (list == 0)
                return nullptr;
            Tracked* gone = nullptr; /* het spel kan de lijst van een verdwenen vijand aan een andere geven */
            for (auto& t : s_Tracked) {
                if (t.m_List.load(std::memory_order_acquire) != list)
                    continue;
                if (!Gone(t))
                    return &t;
                gone = &t;
            }
            return gone;
        }

        /*
         * Verdrinken (main+0xb8d520, een van de schadeproeven van een acteur ; +0x18 : zijn acteur, waar : schade 0x15/0x20). Het
         * spel meet het water boven de acteur, en een kopie die wij verplaatsen kan zo in ondiep water verdrinken terwijl hij bij
         * de ander gewoon doorvecht. Volgen wij hem, dan beslist het spel van wie hem leidt. Houdt die op, dan geldt de proef hier
         * weer (idee en adres : BOTW-COOP-PC, NOTICE).
         */
        constexpr std::uintptr_t DrownTest = 0xb8d520;
        constexpr std::uintptr_t DamageTest_Actor = 0x18, Actor_ASList = 0x560;

        HOOK_DEFINE_TRAMPOLINE(DrownTestHook) {
            static bool Callback(std::uintptr_t test, void* a, void* b, void* c, void* d, void* e, void* f) {
                if (!Orig(test, a, b, c, d, e, f))
                    return false;
                const auto actor = *reinterpret_cast<const std::uintptr_t*>(test + DamageTest_Actor);
                /* Langs de reekslijst : een vijand zonder kaartnummer heeft er ook een. */
                const Tracked* t = actor != 0 ? TrackedFor(*reinterpret_cast<const std::uintptr_t*>(actor + Actor_ASList)) : nullptr;
                if (t == nullptr || !t->m_Following.load(std::memory_order_acquire) || Gone(*t))
                    return true;
                const auto hash = t->m_Hash.load(std::memory_order_relaxed);
                static std::atomic<std::uint32_t> s_Told { 0 };
                if (s_Told.exchange(hash, std::memory_order_relaxed) != hash)
                    Logging.Log("[botw-coop] vijand %08x : verdrinkt hier niet, de partner leidt hem", hash);
                return false;
            }
        };

        /* Fil du jeu : inscrit (ou rafraichit) un ennemi actif proche. */
        Tracked* Track(std::uint32_t hash, std::uintptr_t list, bool following, std::uint64_t frame) {
            Tracked* freeSlot = nullptr;
            Tracked* oldest = &s_Tracked[0];
            for (auto& t : s_Tracked) {
                if (t.m_Hash.load(std::memory_order_relaxed) == hash) {
                    t.m_List.store(list, std::memory_order_release);
                    t.m_Following.store(following, std::memory_order_release);
                    t.m_SeenFrame.store(frame, std::memory_order_relaxed);
                    return &t;
                }
                const auto seen = t.m_SeenFrame.load(std::memory_order_relaxed);
                if (freeSlot == nullptr && (t.m_Hash.load(std::memory_order_relaxed) == 0 || frame - seen > 30))
                    freeSlot = &t;
                if (seen < oldest->m_SeenFrame.load(std::memory_order_relaxed))
                    oldest = &t;
            }
            Tracked* t = freeSlot != nullptr ? freeSlot : oldest;
            static int s_NoListLogs = 0;
            if (list == 0 && s_NoListLogs++ < 20)
                Logging.Log("[botw-coop] vijandanimatie : %08x zonder reekslijst (acteur+0x560), animaties niet gedeeld", hash);
            t->m_List.store(0, std::memory_order_release);
            t->m_Hash.store(hash, std::memory_order_relaxed);
            t->m_Following.store(following, std::memory_order_relaxed);
            t->m_SeenFrame.store(frame, std::memory_order_relaxed);
            for (int s = 0; s < SeqSlots; s++) {
                t->m_SeqSent[s] = t->m_Seq[s].Count();
                t->m_BlockedPlayed[s] = t->m_Blocked[s].Count();
                t->m_WantSent[s] = t->m_Want[s].Count();
            }
            t->m_List.store(list, std::memory_order_release);
            return t;
        }

        std::uint32_t s_BlockedReplays = 0;

        /* Fil du jeu, au moment ou notre copie reprend la main : joue la derniere sequence que notre IA avait
           demandee pendant qu'on suivait (refusee alors), et l'annonce comme toute sequence de la copie qui fait foi. */
        void ReplayBlocked(const coop::game::ActorInfo& info, Tracked* t, int slot) {
            char name[sizeof(SeqMsg::m_Name)] = {};
            std::uint32_t count = 0;
            if (t->m_Blocked[slot].Count() == t->m_BlockedPlayed[slot] || !t->m_Blocked[slot].Read(name, count))
                return;
            t->m_BlockedPlayed[slot] = count;
            if (name[0] == '\0')
                return;
            s_ReplayList.store(t->m_List.load(std::memory_order_relaxed), std::memory_order_release);
            const bool ok = coop::game::PlayActorSequence(info.m_Actor, name, slot);
            s_ReplayList.store(0, std::memory_order_release);
            if (ok)
                t->m_Seq[slot].Write(name); /* annoncee a l'autre joueur, qui suit desormais */
            if (s_BlockedReplays++ < 100)
                Logging.Log("[botw-coop] vijandanimatie : %s %08x neemt het over, speelt zijn geweigerde verzoek \"%s\" slot %d opnieuw af%s",
                    info.m_Name, info.m_HashId, name, slot, ok ? "" : " GEWEIGERD");
        }

        /* Position des ennemis : reglages (choix, pas des mesures). */
        constexpr float         PosRadius = 150.0f;      /* on ne s'occupe que des ennemis a moins de 150 m */
        constexpr float         PuzzleRadius = 40.0f;    /* objets d'enigme a moins de 40 m (NOTES 6.23) */
        constexpr float         PuzzleTurnTolerance = 0.03f; /* ecart d'un terme de rotation (~2 degres) */
        constexpr std::uint64_t PosLifetimeUs = 3000000;
        constexpr std::uint64_t PosKeepAliveUs = 1000000;
        constexpr std::uint64_t PosMoveIntervalUs = 200000;
        constexpr float         PosMinMove = 0.05f;      /* ... ou des que l'ennemi a bouge de 5 cm */
        constexpr float         PosHysteresis = 2.0f;    /* l'autre fait foi s'il est plus pres de 2 m */
        constexpr float         PosDeadZone = 0.15f;     /* ecart tolere sans correction */
        constexpr float         PosSnap = 10.0f;         /* objets d'enigme : au-dela, saut direct */
        std::uint64_t s_LastPositionUpdateUs = 0;
        std::uint64_t s_PositionNowUs = 0;
        std::uint64_t s_WorldResumedUs = 0; /* laatste beeld waarin onze wereld stilstond (menu) */
        PositionCorrection s_EnemyCorrection{};
        bool PositionFresh(std::uint64_t at) {
            return at != 0 && s_PositionNowUs - at < PosLifetimeUs;
        }
        std::uint64_t s_PosSent = 0, s_PosApplied = 0, s_PosLogs = 0;
        /* Bilan periodique (les changements de role ne sont journalises que 60 fois par session) : changements
           depuis le dernier bilan, ennemis suivis / faisant foi a la derniere image. */
        std::uint64_t s_RoleChanges = 0, s_RoleChangesTotal = 0;
        int s_FollowedNow = 0, s_LeadNow = 0;
#ifdef COOP_TEST_KIT
        float s_KitNearDist = 1.0e6f; /* dichtstbijzijnde vijand in dit beeld (schadeproef) */
        coop::game::ActorInfo s_KitNear {};
        float s_KitMoved = 0.0f; /* afstand die onze leidende vijanden samen aflegden sinds de vorige proefregel */
#endif
        float s_PlayerPos[3] = {};
        bool s_HavePlayer = false;

        /*
         * Rayons des Gardiens (NOTES 5.91, essai gl1) : chaque jeu garde l'IA de ses ennemis, et le Gardien
         * ne passe pas par les sequences d'animation (bloquees sur une copie suivie). Chez celui qui suit,
         * la copie tirait donc sur son propre Link alors que le joueur le plus proche (qui fait foi) etait
         * l'autre : le Gardien attaquait les deux joueurs a la fois. Le tir est un acteur GuardianBeam (vu
         * dans les deux mondes en gl1) ; celui dont le Gardien le plus proche est une copie suivie est retire.
         */
        struct BeamSeen {
            std::uintptr_t m_Actor = 0;
            float          m_Pos[3] = {};
        };
        struct GuardianSeen {
            std::uint32_t m_Hash = 0;
            float         m_Pos[3] = {};
            bool          m_Following = false; /* zijn schoten hier weghalen */
        };
        constexpr int   MaxBeams = 32, MaxGuardians = 24;
        constexpr float BeamOwnerRadius = 120.0f; /* au-dela, aucun Gardien n'est tenu pour le tireur (choix) */
        BeamSeen     s_Beams[MaxBeams];
        GuardianSeen s_Guardians[MaxGuardians];
        int          s_BeamCount = 0, s_GuardianCount = 0;
        std::uint64_t  s_BeamsRemoved = 0;
        /* Rayons en vol (relecture Codex 2026-11-19) : le tireur est fixe a la premiere image ou le rayon est
           vu tire (pres du canon, 3,8 m en gl4), pas recalcule pendant le vol ; une entree disparait des que
           son rayon n'est plus vu tire (une adresse reutilisee par un rayon suivant repart de zero). */
        struct BeamTrack {
            std::uintptr_t m_Actor = 0;
            std::uint32_t  m_Owner = 0;   /* 0 : aucun Gardien a moins de BeamOwnerRadius */
            float          m_OwnerDist = 0;
            std::uint64_t  m_SeenFrame = 0;
            bool           m_Removed = false;
        };
        BeamTrack s_BeamTracks[MaxBeams];
        coop::beam_rules::Stuck s_StuckShots[MaxBeams]; /* vlak naast hun schutter */

        void NoteGuardian(const coop::game::ActorInfo& info, bool following) {
            if (s_GuardianCount >= MaxGuardians || std::strncmp(info.m_Name, "Enemy_Guardian", 14) != 0)
                return;
            GuardianSeen& g = s_Guardians[s_GuardianCount++];
            g.m_Hash = info.m_HashId;
            std::memcpy(g.m_Pos, info.m_Pos, sizeof(g.m_Pos));
            g.m_Following = following;
        }

        /* Vijanden en schoten van dit beeld die onze speler niet mogen raken (player_damage::g_Harmless). */
        int s_HarmlessCount = 0;

        void NoteHarmless(std::uintptr_t actor) {
            if (s_HarmlessCount < coop::player_damage::MaxHarmless)
                coop::player_damage::g_Harmless[s_HarmlessCount++].store(actor, std::memory_order_release);
        }

        void EndHarmless() {
            for (int i = s_HarmlessCount; i < coop::player_damage::MaxHarmless; i++)
                coop::player_damage::g_Harmless[i].store(0, std::memory_order_release);
        }

        /* Blijft een schot vlak naast zijn schutter in de lucht hangen ? Dan is het toch geen wapen in rust. */
        bool HangsHere(const BeamSeen& beam, float ownerDist) {
            coop::beam_rules::Stuck* slot = nullptr;
            for (auto& s : s_StuckShots) {
                if (s.Actor() == beam.m_Actor)
                    return s.See(beam.m_Actor, beam.m_Pos, ownerDist, s_PositionNowUs);
                bool seen = false;
                for (int b = 0; b < s_BeamCount && !seen; b++)
                    seen = s_Beams[b].m_Actor == s.Actor();
                if (!seen)
                    slot = &s;
            }
            return slot != nullptr && slot->See(beam.m_Actor, beam.m_Pos, ownerDist, s_PositionNowUs);
        }

        void HandleBeams() {
            /* Entrees dont le rayon n'est plus vu tire a cette image : effacees (fin du vol, retrait, rechargement). */
            for (auto& tr : s_BeamTracks) {
                bool seen = false;
                for (int b = 0; b < s_BeamCount && !seen; b++)
                    seen = s_Beams[b].m_Actor == tr.m_Actor;
                if (!seen)
                    tr = BeamTrack {};
            }
            for (int b = 0; b < s_BeamCount; b++) {
                const BeamSeen& beam = s_Beams[b];
                BeamTrack* tr = nullptr;
                for (auto& t : s_BeamTracks)
                    if (t.m_Actor == beam.m_Actor)
                        tr = &t;
                if (tr == nullptr) {
                    /* Premiere image ou ce rayon est vu tire : son tireur est le Gardien le plus proche, maintenant. */
                    for (auto& t : s_BeamTracks)
                        if (t.m_Actor == 0) {
                            tr = &t;
                            break;
                        }
                    if (tr == nullptr)
                        continue; /* plus de MaxBeams rayons en vol : ignore (choix) */
                    *tr = BeamTrack {};
                    tr->m_Actor = beam.m_Actor;
                    float best = BeamOwnerRadius * BeamOwnerRadius;
                    for (int g = 0; g < s_GuardianCount; g++) {
                        const float dx = s_Guardians[g].m_Pos[0] - beam.m_Pos[0], dy = s_Guardians[g].m_Pos[1] - beam.m_Pos[1],
                                    dz = s_Guardians[g].m_Pos[2] - beam.m_Pos[2];
                        const float d2 = dx * dx + dy * dy + dz * dz;
                        if (d2 < best) {
                            best = d2;
                            tr->m_Owner = s_Guardians[g].m_Hash;
                        }
                    }
                    tr->m_OwnerDist = std::sqrt(best);
                    /* Rayon colle a son Gardien : acteur de tir au repos, pas un tir (essai gm1 : les
                       GuardianMiniLineBeam_Junior d'un Gardien miniature endormi sont exactement a sa position).
                       Jamais retire : sinon le Gardien de la copie suivie perdrait son arme pour de bon. Un tir
                       de Gardien Stalker est vu a 3,8 m du canon (gl4). Pas garde en suivi : il est reexamine a
                       chaque image, au cas ou il partirait en tir sans quitter la liste (relecture Codex). */
                    if (tr->m_Owner != 0 && tr->m_OwnerDist < coop::beam_rules::OwnRadius && !HangsHere(beam, tr->m_OwnerDist)) {
                        static int s_IdleLogs = 0;
                        if (s_IdleLogs++ < 10)
                            Logging.Log("[botw-coop] Guardian-straal vastgeplakt aan zijn schutter %08x (%.2f m) : in rust, genegeerd", tr->m_Owner,
                                static_cast<double>(tr->m_OwnerDist));
                        *tr = BeamTrack {};
                        continue;
                    }
                    static int s_SeenLogs = 0;
                    if (s_SeenLogs++ < 30)
                        Logging.Log("[botw-coop] Guardian-straal afgevuurd op (%.1f, %.1f, %.1f) : schutter %08x op %.1f m (%d Guardian(s) genoteerd)",
                            static_cast<double>(beam.m_Pos[0]), static_cast<double>(beam.m_Pos[1]), static_cast<double>(beam.m_Pos[2]),
                            tr->m_Owner, static_cast<double>(tr->m_OwnerDist), s_GuardianCount);
                }
                tr->m_SeenFrame = s_FrameNow.load(std::memory_order_relaxed);
                if (tr->m_Owner == 0 || tr->m_Removed)
                    continue;
                /* Role actuel du tireur (il peut changer pendant le vol). */
                bool following = false;
                for (int g = 0; g < s_GuardianCount; g++)
                    if (s_Guardians[g].m_Hash == tr->m_Owner)
                        following = s_Guardians[g].m_Following;
                if (!following)
                    continue;
                if (coop::config::g_PartnerEnemySafe)
                    NoteHarmless(beam.m_Actor); /* het weghalen duurt even : tot dan raakt het ons ook niet */
                const bool ok = coop::game::DeleteActor(beam.m_Actor);
                tr->m_Removed = true; /* retrait demande (deleteLater) : pas de second appel */
                s_BeamsRemoved++;
                if (s_BeamsRemoved <= 20 || s_BeamsRemoved % 50 == 0)
                    Logging.Log("[botw-coop] Guardian-straal : schot van de gevolgde kopie %08x (op %.1f m bij het schot) %s, nr.%lu",
                        tr->m_Owner, static_cast<double>(tr->m_OwnerDist), ok ? "weggehaald" : "NIET weggehaald", s_BeamsRemoved);
            }
        }

        constexpr int Capacity = 256; /* 128 avant les objets d'enigme (NOTES 6.23) */
        Entry s_Entries[Capacity];
        std::uint32_t s_Hashes[Capacity] = {}; /* zelfde plekken, om in te zoeken : een Entry is groot en dit gebeurt per acteur */
        std::uint64_t s_HashBits[64] = {};     /* 4096 bits : staat het bit van een nummer uit, dan staat het zeker niet in s_Hashes */
        int s_Next = 0;
        std::uint64_t s_StageRevision = 0;
        std::uint64_t s_Frames = 0, s_Sent = 0, s_Applied = 0;
        std::uint64_t s_ActionUs = 0; /* laatste actie van onze speler (slag, schot, worp), 0 = nooit */

        std::uint32_t HashBit(std::uint32_t hash) { return (hash ^ hash >> 12) & 4095u; }

        void SetHash(int slot, std::uint32_t hash) {
            s_Hashes[slot] = hash;
            std::uint64_t bits[64] = {};
            for (const std::uint32_t h : s_Hashes)
                bits[HashBit(h) / 64] |= 1ull << HashBit(h) % 64;
            std::memcpy(s_HashBits, bits, sizeof(bits));
        }

        Entry* Find(std::uint32_t hash, bool create) {
            const bool maybe = hash == 0 || (s_HashBits[HashBit(hash) / 64] >> HashBit(hash) % 64 & 1) != 0;
            for (int i = 0; i < Capacity && maybe; i++)
                if (s_Hashes[i] == hash && s_Entries[i].m_Hash == hash) /* elders leeggemaakt : s_Hashes loopt dan achter */
                    return &s_Entries[i];
            if (!create)
                return nullptr;
            for (int i = 0; i < Capacity; i++)
                if (s_Entries[i].m_Hash == 0) {
                    s_Entries[i] = {};
                    s_Entries[i].m_Hash = hash;
                    SetHash(i, hash);
                    return &s_Entries[i];
                }
            /* Table pleine : on recycle a tour de role. */
            Entry& e = s_Entries[s_Next];
            SetHash(s_Next, hash);
            s_Next = (s_Next + 1) % Capacity;
            e = {};
            e.m_Hash = hash;
            return &e;
        }

        /*
         * Buit voor beide spelers (loot_rules.hpp) : vijanden uit de lijst die hier aan het sterven zijn, door onze
         * speler of omdat de partner ze versloeg. Zolang ze hier staan haalt objects.cpp ze niet weg.
         * Tijden en afstand : keuzes, geen metingen.
         */
        struct Dying {
            std::uint32_t  m_Hash = 0;
            std::uintptr_t m_Actor = 0;
            int            m_From = 0;         /* 0 = onze eigen klap */
            char           m_Name[48] = {};
            float          m_Pos[3] = {};
            std::uint64_t  m_SeenFrame = 0;
            std::uint64_t  m_StartUs = 0;
            std::uint64_t  m_PlayedUs = 0;     /* sterftijd zonder pauze (menu open : de kopie staat dan stil) */
            std::uint64_t  m_GoneUs = 0;       /* kopie uit de lijst verdwenen */
            int            m_ItemsBefore = -1; /* losse Item_* vlakbij bij het begin ; -1 = nog niet geteld */
            int            m_ItemsMost = 0;
            bool           m_HeldLogged = false;
        };
        Dying s_Dying[16];
        constexpr std::uint64_t DyingLimitUs = 20000000;      /* zo lang mag het sterven duren */
        constexpr std::uint64_t DyingHardLimitUs = 180000000; /* ook als de klok van het spel stilstaat */
        constexpr std::uint64_t LootWatchUs = 3000000;        /* daarna nog zo lang de buit tellen */
        constexpr std::uint64_t LootGraceFrames = 60;         /* vlag voor het bericht "leven 0" uit : ~2 s wachten */
        constexpr float         LootRadius = 12.0f;
        std::uint64_t s_DyingPassUs = 0;
        std::atomic<bool> s_WorldStopped { false };
        std::atomic<std::uint64_t> s_PulseMs { 0 };

        /* Vijanden uit de lijst die hier sinds de laatste bloedmaan gestorven zijn : geen tweede keer door de partner. */
        std::uint32_t s_Looted[128];
        int s_LootedCount = 0;

        bool Looted(std::uint32_t hash) {
            const int n = s_LootedCount < 128 ? s_LootedCount : 128;
            for (int i = 0; i < n; i++)
                if (s_Looted[i] == hash)
                    return true;
            return false;
        }

        Dying* DyingFor(std::uint32_t hash) {
            for (auto& d : s_Dying)
                if (hash != 0 && d.m_Hash == hash)
                    return &d;
            return nullptr;
        }

        /* Vijand zonder kaartnummer : dat van de nachtvijanden, of van een kopie van een kaartvijand van de partner. Of een wild paard. */
        std::uintptr_t s_NightActor = 0; /* laatste nachtvijand : die ruimt night_enemies.cpp zelf op */
        bool Numbered(coop::game::ActorInfo& info) {
            if (coop::wild_horses::Number(info))
                return true;
            if (!coop::night_enemies::Number(info)) {
                if (s_NightActor == info.m_Actor)
                    s_NightActor = 0; /* zijn adres is nu van een andere vijand */
                return coop::enemy_presence::Number(info);
            }
            s_NightActor = info.m_Actor;
            return true;
        }

        /* Weg te halen na het rondje langs de vijanden (nooit tijdens het doorlopen van de lijst). */
        std::uintptr_t s_Removals[16];
        int s_RemovalCount = 0;

        /*
         * Wat dood is voor de een, is dood voor allebei tot de bloedmaan. Meestal haalt objects.cpp de kopie weg als de vlag
         * van de vijand komt, maar soms komt die niet (sessie 22-12-2026 : twee Bokoblins kwamen 20 minuten later terug met
         * 1 leven). Alleen in de open wereld : in een shrine kan een deur op de dood van een vijand wachten.
         */
        void RemoveDead(const coop::game::ActorInfo& info, Entry& e, const char* stageKey) {
            if (e.m_DeadUs == 0 || std::strcmp(stageKey, "MainField") != 0 || !coop::presence_rules::DeathCounts(info.m_Name)
                || info.m_Actor == s_NightActor || DyingFor(info.m_HashId) != nullptr)
                return;
            const std::uint64_t now = coop::clock::NowUs();
            const std::uint32_t id = coop::game::GetActorId(info.m_Actor);
            if (e.m_DeadId != 0 && id == e.m_DeadId) {
                e.m_DeadUs = 0; /* dezelfde acteur leeft weer : het spel telt dit niet als dood */
                return;
            }
            if (e.m_RemoveAtUs == 0)
                e.m_RemoveAtUs = now + coop::presence_rules::DeathWaitUs(info.m_Name, e.m_DeadSaved || e.m_DeadId != 0);
            if (now < e.m_RemoveAtUs || s_RemovalCount >= static_cast<int>(sizeof(s_Removals) / sizeof(s_Removals[0])))
                return;
            s_Removals[s_RemovalCount++] = info.m_Actor;
            e.m_RemoveAtUs = now + 2000000; /* staat hij er dan nog, nog eens */
            static int s_DeadLogs = 0;
            if (s_DeadLogs++ < 200)
                Logging.Log("[botw-coop] vijanddood : %s %08x is al verslagen (%s, %.1f s geleden) maar staat hier nog, weggehaald", info.m_Name,
                    info.m_HashId, e.m_DeadId != 0 ? "door ons" : e.m_DeadSaved ? "eerder" : "door de partner", static_cast<double>(now - e.m_DeadUs) / 1e6);
        }

        /* Faux als de tabel vol is. */
        bool StartDying(const coop::game::ActorInfo& info, int from) {
            Dying* d = DyingFor(info.m_HashId);
            for (auto& slot : s_Dying)
                if (d == nullptr && slot.m_Hash == 0)
                    d = &slot;
            if (d == nullptr) {
                Logging.Log("[botw-coop] buit : te veel stervende vijanden, %s %08x niet gevolgd", info.m_Name, info.m_HashId);
                return false;
            }
            *d = Dying {};
            d->m_Hash = info.m_HashId;
            d->m_Actor = info.m_Actor;
            d->m_From = from;
            std::strncpy(d->m_Name, info.m_Name, sizeof(d->m_Name) - 1);
            std::memcpy(d->m_Pos, info.m_Pos, sizeof(d->m_Pos));
            d->m_SeenFrame = s_Frames;
            d->m_StartUs = coop::clock::NowUs();
            if (!Looted(info.m_HashId))
                s_Looted[s_LootedCount++ % 128] = info.m_HashId;
            return true;
        }

        bool CountItems(const coop::game::ActorInfo& info, void* user) {
            if (info.m_Name == nullptr || std::strncmp(info.m_Name, "Item_", 5) != 0)
                return false;
            auto* counts = static_cast<int*>(user);
            for (std::size_t i = 0; i < sizeof(s_Dying) / sizeof(s_Dying[0]); i++) {
                const float dx = info.m_Pos[0] - s_Dying[i].m_Pos[0], dy = info.m_Pos[1] - s_Dying[i].m_Pos[1],
                            dz = info.m_Pos[2] - s_Dying[i].m_Pos[2];
                counts[i] += s_Dying[i].m_Hash != 0 && dx * dx + dy * dy + dz * dz < LootRadius * LootRadius;
            }
            return false;
        }

        /* Na elk rondje langs de vijanden : is de kopie klaar met sterven, en wat ligt er ? */
        void UpdateDying() {
            const std::uint64_t now = coop::clock::NowUs();
            const std::uint64_t elapsed = s_DyingPassUs != 0 ? now - s_DyingPassUs : 0;
            s_DyingPassUs = now;
            const bool playing = !s_WorldStopped.load(std::memory_order_relaxed);
            bool any = false;
            for (const auto& d : s_Dying)
                any = any || d.m_Hash != 0;
            if (!any)
                return;
            int counts[sizeof(s_Dying) / sizeof(s_Dying[0])] = {};
            coop::game::ForEachNamedActor([](const char* name) { return std::strncmp(name, "Item_", 5) == 0; }, CountItems, counts);
            for (std::size_t i = 0; i < sizeof(s_Dying) / sizeof(s_Dying[0]); i++) {
                Dying& d = s_Dying[i];
                if (d.m_Hash == 0)
                    continue;
                if (d.m_ItemsBefore < 0)
                    d.m_ItemsBefore = d.m_ItemsMost = counts[i];
                if (counts[i] > d.m_ItemsMost)
                    d.m_ItemsMost = counts[i];
                if (playing)
                    d.m_PlayedUs += elapsed;
                if (d.m_GoneUs == 0 && d.m_SeenFrame != s_Frames) {
                    d.m_GoneUs = now;
                    Logging.Log("[botw-coop] buit : %s %08x is hier zelf gestorven na %.1f s", d.m_Name, d.m_Hash,
                        static_cast<double>(now - d.m_StartUs) / 1e6);
                }
                if (d.m_GoneUs != 0 && now - d.m_GoneUs >= LootWatchUs) {
                    Logging.Log("[botw-coop] buit : %s %08x klaar (%s), %d nieuw(e) voorwerp(en) op de grond gezien", d.m_Name, d.m_Hash,
                        d.m_From != 0 ? "verslagen door de partner" : "door ons verslagen", d.m_ItemsMost - d.m_ItemsBefore);
                    d = Dying {};
                } else if (d.m_GoneUs == 0 && (d.m_PlayedUs >= DyingLimitUs || now - d.m_StartUs >= DyingHardLimitUs)) {
                    Logging.Log("[botw-coop] buit : %s %08x staat er na %.0f s nog, NIET zelf gestorven%s", d.m_Name, d.m_Hash,
                        static_cast<double>(now - d.m_StartUs) / 1e6, d.m_From != 0 ? ", weggehaald" : "");
                    /* Net nog gezien (m_SeenFrame), dus het is nog dezelfde acteur. Zijn vlag kan hier al op 1 staan :
                       dan haalt objects.cpp hem niet meer weg. */
                    if (d.m_From != 0)
                        coop::game::DeleteActor(d.m_Actor);
                    d = Dying {};
                }
            }
        }

        /*
         * Eigen, los exemplaar per speler (solo_rules.hpp) : geen plek, animatie of leiding delen. Alleen wie er samen tegen
         * vecht, deelt de schade (encounters::OnSoloEnemy). De kopie van een bom van de partner doet hier niets : zijn eigen
         * wereld telt die schade.
         */
        void OnSolo(const coop::game::ActorInfo& info) {
            int life = 0, maxLife = 0;
            std::uintptr_t lifePtr = 0;
            if (!coop::game::GetEnemyLife(info.m_Actor, life, maxLife, lifePtr))
                return;
            Entry* e = Find(info.m_HashId, true);
            const std::uint32_t id = coop::game::GetActorId(info.m_Actor);
            if (e->m_LifeId != id) { /* nieuw exemplaar : een oude klap telt niet meer */
                e->m_LifeId = id;
                e->m_LastLife = -1;
                e->m_OurHitUs = e->m_FellUs = e->m_StuckUs = 0;
                static coop::log_budget::Budget s_NewLogs { 100 };
                if (s_NewLogs.Allow())
                    Logging.Log("[botw-coop] eigen vijand : %s %08x is hier van ons alleen (leven %d van %d)", info.m_Name, info.m_HashId, life, maxLife);
            }
            /* Van een partner met een oudere mod, of een oude stand van de server. */
            e->m_Pending = {};
            e->m_DeadUs = 0;
            e->m_Following = e->m_Harmless = false;
            const int before = e->m_LastLife;
            if (life > 0 && life < before) {
                const auto blast = coop::bombs::FromPartnerBlast(info.m_Pos, nullptr);
                if (blast != 0 && blast != e->m_Blast) {
                    e->m_Blast = blast;
                    std::memcpy(reinterpret_cast<void*>(lifePtr), &before, sizeof(before));
                    life = before;
                }
            }
            if (before > 0 && life < before)
                e->m_OurHitUs = coop::clock::NowUs();
            bool byPartner = false;
            const auto now = coop::clock::NowUs();
            life = coop::encounters::OnSoloEnemy(info, id, life, maxLife, lifePtr,
                e->m_OurHitUs != 0 ? now - e->m_OurHitUs : coop::solo_rules::NeverHit, byPartner);
            if (byPartner)
                if (Tracked* t = TrackedByHash(info.m_HashId))
                    t->m_HurtFrame.store(s_Frames, std::memory_order_release);
            if (before > 0 && life <= 0) {
                coop::cutscene::NoteWorldChange(byPartner);
                coop::weapons::NoteKill(info.m_Pos, true); /* zijn buit is voor ons, de partner krijgt die van de zijne */
                static coop::log_budget::Budget s_KillLogs { 100 };
                if (s_KillLogs.Allow())
                    Logging.Log("[botw-coop] eigen vijand : %s %08x %s, eigen buit", info.m_Name, info.m_HashId,
                        byPartner ? "samen verslagen" : "door ons verslagen");
                e->m_FellUs = now;
            }
            /* Een Stalnox staat weer op als zijn oog heel blijft ; bij een ander is dit fout. Alleen melden. */
            if (e->m_FellUs != 0 && (life > 0 || now - e->m_FellUs > 20000000)) {
                Logging.Log(life > 0 ? "[botw-coop] eigen vijand : %s %08x staat weer op met leven %d"
                                     : "[botw-coop] eigen vijand : %s %08x ligt er na 20 s nog, leven %d", info.m_Name, info.m_HashId, life);
                e->m_FellUs = 0;
            }
            /* Molduga : blijft het sterven hangen, dan mag Link het afmaken. Alleen speeltijd telt, geen menu of filmpje. */
            if (life > 0 || !coop::solo_rules::Burrows(info.m_Name))
                e->m_StuckUs = 0;
            else if (!s_WorldStopped.load(std::memory_order_relaxed) && e->m_SoloSeenUs != 0)
                e->m_StuckUs += std::min<std::uint64_t>(now - e->m_SoloSeenUs, 500000);
            e->m_SoloSeenUs = now;
            if (e->m_StuckUs >= coop::solo_rules::StuckDeadUs) {
                life = 1;
                std::memcpy(reinterpret_cast<void*>(lifePtr), &life, sizeof(life));
                Logging.Log("[botw-coop] eigen vijand : %s %08x sterft niet vanzelf, terug naar leven 1 : de volgende klap van Link telt",
                    info.m_Name, info.m_HashId);
                e->m_StuckUs = 0;
            }
            e->m_LastLife = life;
        }

        bool OnActor(const coop::game::ActorInfo& info, void* context) {
            if (coop::game::ActorInfo numbered = info; Numbered(numbered))
                return OnActor(numbered, context);
            if (info.m_HashId == 0 || info.m_Name == nullptr || std::strncmp(info.m_Name, "Enemy_", 6) != 0)
                return false;
            const auto& stage = *static_cast<const coop::game::LoadedStage*>(context);
            const bool questLocal = coop::flags::IsQuestLocalEnemy(info.m_HashId, stage.m_Key);
            /* Ook die van een opdracht ; andere opdrachtbazen houden hun rencontre commune. */
            if (coop::solo_rules::IsSolo(info.m_Name)) {
                OnSolo(info);
                return false;
            }
            if (coop::presence_rules::IsSkyDragon(info.m_Name))
                return false;
            if (questLocal) {
                /* Ennemi de quete protege : individuel, sauf rencontre commune ouverte par le relais (encounters.cpp). */
                coop::encounters::OnQuestEnemy(info);
                return false;
            }
            /* Voor GetEnemyLife : een kopie die verdwijnt is niet meer actief, maar staat nog in de lijst. */
            if (Dying* d = DyingFor(info.m_HashId); d != nullptr && d->m_Actor == info.m_Actor && d->m_GoneUs == 0) {
                d->m_SeenFrame = s_Frames;
                std::memcpy(d->m_Pos, info.m_Pos, sizeof(d->m_Pos));
            }
            int life = 0, maxLife = 0;
            std::uintptr_t lifePtr = 0;
            if (!coop::game::GetEnemyLife(info.m_Actor, life, maxLife, lifePtr))
                return false;
            Entry* e = Find(info.m_HashId, true);
            const bool bothLoot = coop::loot_rules::BothGetLoot(info.m_Name);
            const std::uint32_t lifeId = coop::game::GetActorId(info.m_Actor);
            if (e->m_LifeId != 0 && lifeId != e->m_LifeId && e->m_LastLife > 0 && life > e->m_LastLife && PositionFresh(e->m_RemoteDistAtUs)
                && (e->m_Pending.m_Life < 0 || e->m_Pending.m_Life > e->m_LastLife))
                e->m_Pending.m_Life = e->m_LastLife; /* hier opnieuw geladen, bij de partner nog gewond */
            e->m_LifeId = lifeId;
            if (life > 0)
                RemoveDead(info, *e, stage.m_Key);
            if (life <= 0)
                if (Tracked* t = TrackedByHash(info.m_HashId))
                    t->m_HurtFrame.store(s_Frames, std::memory_order_release); /* mort chez nous : son IA joue la fin */

            /* Eerst wat hier gebeurde, dan pas wat de partner meldt : anders verdween onze klap onder de zijne. */
            const int before = e->m_LastLife;
            const bool deathByLife = std::strncmp(info.m_Name, "Enemy_SiteBoss_", 15) == 0
                || std::strcmp(info.m_Name, "Enemy_Ganon") == 0 || std::strcmp(info.m_Name, "Enemy_GanonBeast") == 0;
            if (e->m_LastLife > 0 && life <= 0) {
                coop::cutscene::NoteWorldChange(false);
                coop::gesture::g_EnemiesDown.fetch_add(1, std::memory_order_relaxed);
                coop::weapons::NoteKill(info.m_Pos, bothLoot || deathByLife);
            }
            if (bothLoot && e->m_LastLife > 0 && life <= 0 && StartDying(info, 0))
                Logging.Log("[botw-coop] buit : %s %08x door ons verslagen, hier gewone buit", info.m_Name, info.m_HashId);
            /* Bom van de partner : zijn wereld meldt het nieuwe leven al, meestal voor onze kopie ontploft. Die telde dan nog een
               keer. Een keer per bom, zodat een klap van onze speler even later gewoon telt. */
            if (life > 0 && life < e->m_LastLife) {
                const auto blast = coop::bombs::FromPartnerBlast(info.m_Pos, nullptr);
                if (blast != 0 && blast != e->m_Blast) {
                    e->m_Blast = blast;
                    static coop::log_budget::Budget s_BlastLogs { 40 };
                    if (s_BlastLogs.Allow())
                        Logging.Log("[botw-coop] vijandleven : %s %08x %d -> %d door de kopie van een bom van de partner, hier niet geteld",
                            info.m_Name, info.m_HashId, e->m_LastLife, life);
                    std::memcpy(reinterpret_cast<void*>(lifePtr), &e->m_LastLife, sizeof(e->m_LastLife));
                    life = e->m_LastLife;
                }
            }
            if (e->m_LastLife >= 0 && life < e->m_LastLife) {
                e->m_OurHitUs = coop::clock::NowUs();
                if (life <= 0) {
                    e->m_DeadUs = e->m_OurHitUs;
                    e->m_DeadId = lifeId;
                    e->m_RemoveAtUs = 0;
                }
                if (Tracked* t = TrackedByHash(info.m_HashId))
                    t->m_HurtFrame.store(s_Frames, std::memory_order_release);
                const bool struck = s_ActionUs != 0 && e->m_OurHitUs - s_ActionUs < coop::life_rules::ActionUs;
                if (struck)
                    e->m_StruckUs = e->m_OurHitUs;
                /* Bij de partner al dood : een klap die er iets van overlaat zou hem in de server weer laten leven. */
                const bool late = life > 0 && e->m_Pending.m_Life == 0;
                const bool pushed = !late && g_Outgoing.Push({ info.m_HashId, static_cast<std::uint32_t>(life < 0 ? 0 : life),
                    s_StageRevision, 0, 0, static_cast<std::uint32_t>(struck ? e->m_LastLife : 0) });
                s_Sent += pushed;
                if (s_Sent <= 40 || s_Sent % 50 == 0)
                    Logging.Log("[botw-coop] vijandleven : %s %08x %d -> %d bij ons (max %d)%s, nr.%lu",
                        info.m_Name, info.m_HashId, e->m_LastLife, life, maxLife, pushed ? ", gemeld" : late ? ", al verslagen door de partner" : ", wachtrij vol", s_Sent);
            }
            e->m_LastLife = life; /* une remontee (ennemi reapparu) est simplement retenue */

            if (e->m_Pending.m_Life >= 0) {
                /* Jamais moins de 1 : la mort passe par le drapeau de l'ennemi (objects.cpp). Sauf les Fleaux
                   (Enemy_SiteBoss_*) : ils n'ont pas de drapeau de carte (« ABSENT de la table », essai bc2) ;
                   tue chez J1, le Fleau du chateau restait a 1 point chez J2 pendant que J1 passait au Fleau
                   suivant (NOTES 5.94). Leur vie peut donc tomber a 0 : chaque jeu joue sa mort et sa suite. */
                /* Meme chose pour Ganon (Enemy_Ganon, Enemy_GanonBeast) : tenu a 1 point chez J2, il restait en
                   combat pendant que J1 passait a la suite (essai bc3). */
                /* Onze speler sloeg net ook : beide klappen tellen (life_rules.hpp). */
                const bool both = before > 0 && e->m_StruckUs != 0
                    && coop::clock::NowUs() - e->m_StruckUs < coop::life_rules::TogetherUs;
                /* Buit voor allebei : na een verse dood bij de partner sterft onze kopie ook echt. */
                bool dieHere = false;
                if (bothLoot && e->m_Pending.m_Life < 1 && life > 0) {
                    const auto verdict = coop::loot_rules::Judge(e->m_KillFrom,
                        e->m_KillAtUs != 0 ? coop::clock::NowUs() - e->m_KillAtUs : 0, before > 0, Looted(info.m_HashId));
                    dieHere = verdict == coop::loot_rules::Verdict::Die && StartDying(info, e->m_KillFrom);
                    e->m_NoLoot = !dieHere;
                    if (dieHere)
                        coop::weapons::NoteKill(info.m_Pos, true);
                    static int s_LootLogs = 0;
                    if (s_LootLogs++ < 200)
                        Logging.Log("[botw-coop] buit : %s %08x verslagen door J%d -> %s", info.m_Name, info.m_HashId, e->m_KillFrom,
                            dieHere ? "onze kopie sterft ook, eigen buit" : coop::loot_rules::Reason(verdict));
                    if (dieHere)
                        if (Tracked* t = TrackedByHash(info.m_HashId))
                            t->m_HurtFrame.store(s_Frames, std::memory_order_release); /* sterfanimatie niet weigeren */
                }
                const int wanted = e->m_Pending.m_Life < 1 ? (deathByLife || dieHere ? 0 : 1) : e->m_Pending.Target(life, both);
                const bool added = both && wanted < e->m_Pending.m_Life;
                if (life > 0 && e->m_Pending.m_Life < 1) {
                    coop::cutscene::NoteWorldChange(true);
                    coop::gesture::g_EnemiesDown.fetch_add(1, std::memory_order_relaxed);
                }
                e->m_Pending = {};
                if (life > wanted) {
                    std::memcpy(reinterpret_cast<void*>(lifePtr), &wanted, sizeof(wanted));
                    s_Applied++;
                    if (s_Applied <= 40 || s_Applied % 50 == 0)
                        Logging.Log("[botw-coop] vijandleven : %s %08x %d -> %d (gemeld door de andere speler%s), nr.%lu",
                            info.m_Name, info.m_HashId, life, wanted, added ? ", samen met onze klap" : "", s_Applied);
                    e->m_LastLife = wanted; /* notre ecriture : pas de renvoi */
                }
            }
            return false;
        }

#ifdef COOP_TEST_HIT_TRACE
        /* Meting voor gelijktijdige klappen : elk beeld, wie raakte welke vijand en hoe lang na onze laatste actie ? */
        std::uint64_t s_HitNowMs = 0, s_HitActionMs = 0;
        bool TraceHit(const coop::game::ActorInfo& info, void*) {
            if (info.m_HashId == 0 || info.m_Name == nullptr || std::strncmp(info.m_Name, "Enemy_", 6) != 0
                || coop::game::GetActorState(info.m_Actor) != 1)
                return false;
            const int hits = coop::game::CountHits(info.m_Actor);
            int life = 0, maxLife = 0;
            std::uintptr_t lifePtr = 0;
            if (hits <= 0 || !coop::game::GetEnemyLife(info.m_Actor, life, maxLife, lifePtr))
                return false;
            static int s_Logs = 0;
            for (int i = 0; i < hits && s_Logs < 2000; i++, s_Logs++) {
                coop::game::HitSource hit;
                coop::game::ReadHitSource(info.m_Actor, i, hit);
                Logging.Log("[botw-coop] klapmeting : %s %08x leven %d, klap %d/%d, geraakt door \"%s\" %lx van \"%s\" %lx, onze actie %d %lu ms geleden, beeld %lu",
                    info.m_Name, info.m_HashId, life, i + 1, hits, hit.m_Name, hit.m_Actor, hit.m_OwnerName, hit.m_Owner,
                    static_cast<int>(coop::anim_state::g_LocalAction.load(std::memory_order_relaxed)), s_HitNowMs - s_HitActionMs, s_Frames);
            }
            return false;
        }
#endif

        /*
         * Acteurs de tir des Gardiens (noms des sbactorpack de la RomFS 1.9.0, 2026-11-21) : GuardianBeam (vu en
         * gl1, Gardien Stalker), GuardianBeamCannon, GuardianBeam_RemainsWind ; Gardiens miniatures des sanctuaires
         * (references dans Enemy_Guardian_Mini_*.sbactorpack) : GuardianMiniBeam*, GuardianMiniLineBeam*,
         * GuardianMiniFinalBeam* (variantes _Junior, _Middle, _Senior). Les Tourelles (B) et Gardiens volants (C)
         * ne nomment pas leur tir dans leur paquet : je ne peux pas confirmer lequel ils utilisent, d'ou le
         * prefixe. Le proprietaire reste le Gardien (Enemy_Guardian*) le plus proche.
         */
        bool IsGuardianShot(const char* name) {
            if (name == nullptr)
                return false;
            /* GuardianBeamCannon n'est pas un tir : c'est le canon fixe au Gardien volant (essai gf1 : etat 1 en
               permanence, a ~3 m de son Gardien qu'il suit partout, comme Guardian_C_Propeller). Le retirer chez celui
               qui suit lui enlevait son arme pour de bon (NOTES 6.08). */
            if (std::strstr(name, "Cannon") != nullptr)
                return false;
            if (std::strncmp(name, "GuardianBeam", 12) == 0)
                return true;
            return std::strncmp(name, "GuardianMini", 12) == 0 && std::strstr(name, "Beam") != nullptr;
        }

        /*
         * Losse voorwerpen in de open wereld. Een voorwerp krijgt pas een plaats in de tabel als het hier verplaatst is
         * of als de ander het meldt ; tot dan onthoudt s_LooseSeen alleen waar het lag. Wie het draagt of net verplaatst
         * heeft, is leidend (EMTX met afstand 0), ook voorbij 40 m, tot het stilligt. De ander zet zijn kopie op die plaats
         * en laat haar daarna met rust : beweegt ze dan toch, dan komt dat door zijn eigen speler en neemt hij de leiding.
         * Afstanden en tijden : keuzes, geen metingen.
         */
        constexpr float         LooseStart = 0.3f;        /* m : zo ver van zijn plek = verplaatst */
        constexpr float         LooseStill = 0.01f;       /* m : minder dan dit = stil (een zwevend voorwerp deint) */
        constexpr float         LooseJump = 5.0f;         /* m per beeld : opnieuw neergezet door het spel */
        constexpr std::uint64_t LooseRestUs = 2000000;    /* zo lang stil = leiding loslaten */
        constexpr std::uint64_t LooseSettleUs = 1000000;  /* zo lang na aankomst nog bijsturen */
        constexpr std::uint64_t LooseReleaseUs = 3000000; /* daarna zo lang geen leiding nemen, behalve in de handen */
        constexpr std::uint64_t LooseIdleUs = 500000;     /* zo lang stil bij de leider = een ander mag het optillen */
        constexpr std::uint64_t LooseTakeUs = 1000000;    /* na overnemen : zo lang heeft de ander om los te laten */
        constexpr std::uint64_t LooseArriveUs = 1000000;  /* na dichterbij komen : kopie nog zo lang op haar plaats houden */
        constexpr float         LooseLift = 0.1f;         /* m boven de ontvangen plaats = hier opgetild */
        constexpr std::uint64_t LooseGoneFrames = 30;     /* zo lang niet gezien = een nieuwe kopie van het spel */
        struct LooseSeen {
            std::uint32_t m_Hash = 0;
            std::uintptr_t m_Actor = 0;
            float m_Base[3] = {};
            float m_Last[3] = {};
            std::uint64_t m_Frame = 0;
        };
        LooseSeen s_LooseSeen[96];
        std::uint32_t s_LooseLogs = 0;

        float Distance(const float a[3], const float b[3]) {
            const float dx = a[0] - b[0], dy = a[1] - b[1], dz = a[2] - b[2];
            return std::sqrt(dx * dx + dy * dy + dz * dz);
        }

        void LogLoose(const coop::game::ActorInfo& info, const char* what) {
            if (s_LooseLogs++ < 120)
                Logging.Log("[botw-coop] los voorwerp : %s %08x %s op (%.1f, %.1f, %.1f)", info.m_Name, info.m_HashId, what,
                    static_cast<double>(info.m_Pos[0]), static_cast<double>(info.m_Pos[1]), static_cast<double>(info.m_Pos[2]));
        }

        /* NoteRuneMoved : voorwerpen die op hun plaats in de tabel wachten. */
        struct RuneMoved {
            std::uint32_t m_Hash = 0;
            std::uint64_t m_Frame = 0;
        };
        RuneMoved s_RuneMoved[4];

        bool TakeRuneMoved(std::uint32_t hash) {
            for (RuneMoved& r : s_RuneMoved)
                if (r.m_Hash == hash) {
                    const bool recent = s_Frames - r.m_Frame <= LooseGoneFrames;
                    r = {};
                    return recent;
                }
            return false;
        }

        /* Nog niet gevolgd voorwerp : waar als het van zijn plek is sinds wij het zagen. */
        bool LooseMoved(const coop::game::ActorInfo& info) {
            LooseSeen* seen = &s_LooseSeen[0];
            for (auto& s : s_LooseSeen) {
                if (s.m_Hash == info.m_HashId) {
                    seen = &s;
                    break;
                }
                if (s.m_Frame < seen->m_Frame)
                    seen = &s;
            }
            if (seen->m_Hash != info.m_HashId && seen->m_Hash != 0 && s_Frames - seen->m_Frame <= 1)
                return false; /* tabel vol met voorwerpen vlakbij */
            if (seen->m_Hash != info.m_HashId || seen->m_Actor != info.m_Actor || s_Frames - seen->m_Frame > LooseGoneFrames
                || Distance(seen->m_Last, info.m_Pos) > LooseJump) {
                seen->m_Hash = info.m_HashId;
                seen->m_Actor = info.m_Actor;
                std::memcpy(seen->m_Base, info.m_Pos, sizeof(seen->m_Base));
            }
            std::memcpy(seen->m_Last, info.m_Pos, sizeof(seen->m_Last));
            seen->m_Frame = s_Frames;
            return Distance(seen->m_Base, info.m_Pos) > LooseStart;
        }

        void ClaimLoose(const coop::game::ActorInfo& info, Entry& e) {
            e.m_Claimed = true;
            e.m_Placed = false; /* pas als het weer stilligt */
            e.m_Unsettled = false;
            e.m_KeepInHands = false;
            e.m_TakenAtUs = 0;
            e.m_MovedAtUs = s_PositionNowUs;
            std::memcpy(e.m_MoveRef, info.m_Pos, sizeof(e.m_MoveRef));
            e.m_SentAtUs = 0; /* meteen melden */
            LogLoose(info, "door ons verplaatst, wij zijn leidend");
        }

        /* Bij Links handen of boven zijn hoofd (geometrie, zoals weapons.cpp voor wapens doet). */
        bool InHands(const float pos[3]) {
            const float dx = pos[0] - s_PlayerPos[0], dy = pos[1] - s_PlayerPos[1], dz = pos[2] - s_PlayerPos[2];
            return dx * dx + dz * dz < 1.3f * 1.3f && dy > 0.3f && dy < 3.2f;
        }

        /*
         * Vlotten : ze drijven vanzelf, dus een beweging zegt niets. Wie erop staat is leidend (EMTX met afstand 0) ;
         * staan beide spelers erop, dan het kleinste nummer. Staat er niemand meer op, dan geldt de gewone regel
         * (dichtstbij, bail van de server). Een vlot waar nog niemand op stond wordt niet gevolgd en drijft per wereld.
         * Romp : 8,3 x 6,1 m (ActorInfo). De andere grenzen zijn keuzes, geen metingen.
         */
        constexpr float RaftDeadZone = 0.3f, RaftTurn = 0.15f; /* m, en verschil van een rotatieterm : golven tellen niet */

        bool OnThisRaft(const coop::game::ActorInfo& info) {
            coop::game::PlayerState st;
            if (!coop::game::ReadPlayer(st) || coop::game::IsPlayerOnRaft(st.m_PlayerActor) != 1)
                return false;
            float m[12];
            coop::game::GetActorMtx(info.m_Actor, m);
            const float d[3] = { s_PlayerPos[0] - m[3], s_PlayerPos[1] - m[7], s_PlayerPos[2] - m[11] };
            const float x = d[0] * m[0] + d[1] * m[4] + d[2] * m[8];
            const float y = d[0] * m[1] + d[1] * m[5] + d[2] * m[9];
            const float z = d[0] * m[2] + d[1] * m[6] + d[2] * m[10];
            return std::fabs(x) < 5.0f && std::fabs(z) < 3.6f && y > -1.0f && y < 3.0f;
        }

        /* Wie is leidend voor dit vlot ? `follow` : wat de gewone regel zegt. */
        bool UpdateRaft(const coop::game::ActorInfo& info, Entry& e, bool fresh, bool follow, int localId) {
            const bool remoteClaim = fresh && e.m_RemoteClaim;
            const bool claim = OnThisRaft(info) && !(remoteClaim && e.m_RemoteFrom < localId);
            if (claim != e.m_Claimed) {
                e.m_Claimed = claim;
                e.m_SentAtUs = 0; /* meteen melden */
                LogLoose(info, claim ? "onze speler staat erop, wij zijn leidend" : "leiding losgelaten");
            }
            return !claim && fresh && (remoteClaim || follow);
        }

        /* Zo ver weg verplaatst onze speler niets : beweegt de kopie daar toch, dan zakt of rolt ze vanzelf. */
        bool LooseFar(const float pos[3]) {
            return Distance(pos, s_PlayerPos) > PuzzleRadius;
        }

        /* Ver weg en net na het terugkomen, elk beeld en ook zonder bericht van de ander : een beweging telt niet als de
           onze (m_ReleasedAtUs), en een kopie die goed lag gaat terug naar haar plaats. */
        void HoldFarLoose(const coop::game::ActorInfo& info, Entry& e) {
            if (LooseFar(info.m_Pos))
                e.m_FarAtUs = s_PositionNowUs;
            std::memcpy(e.m_MoveRef, info.m_Pos, sizeof(e.m_MoveRef));
            e.m_ReleasedAtUs = s_PositionNowUs;
            const float placed[3] = { e.m_PlacedMtx[3], e.m_PlacedMtx[7], e.m_PlacedMtx[11] };
            if (!e.m_Placed || Distance(info.m_Pos, placed) <= PosDeadZone)
                return;
            int rc = coop::game::SetActorCharacterPos(info.m_Actor, e.m_PlacedMtx, false);
            if (rc == -2)
                rc = coop::game::SetActorBodyTransform(info.m_Actor, e.m_PlacedMtx);
            static int s_HoldLogs = 0;
            if (s_HoldLogs++ < 40)
                Logging.Log("[botw-coop] los voorwerp : %s %08x ver weg %.2f m verschoven, teruggelegd (rc=%d)", info.m_Name, info.m_HashId,
                    static_cast<double>(Distance(info.m_Pos, placed)), rc);
        }

        /* Waar als dit losse voorwerp deze image behandeld moet worden (maakt zo nodig de plaats in de tabel). */
        bool IsTrackedLoose(const coop::game::ActorInfo& info) {
            Entry* e = Find(info.m_HashId, false);
            if (e != nullptr && (e->m_Actor != info.m_Actor || s_Frames - e->m_SeenFrame > LooseGoneFrames)) {
                /* Nieuwe kopie van het spel, op de beginplaats : dat is geen beweging van ons. */
                if (PositionFresh(e->m_RemoteAtUs)) {
                    e->m_Claimed = e->m_KeepInHands = false;
                    e->m_Unsettled = true;
                    e->m_Reached = e->m_Placed = false;
                    e->m_SettledAtUs = 0;
                } else {
                    *e = {};
                    e = nullptr;
                }
            }
            if (e == nullptr) {
                const bool raft = coop::puzzle_names::IsRaft(info.m_Name);
                if ((raft || !TakeRuneMoved(info.m_HashId)) /* Stasis schiet het ook verder weg dan 40 m */
                    && (Distance(info.m_Pos, s_PlayerPos) > PuzzleRadius || !(raft ? OnThisRaft(info) : LooseMoved(info))))
                    return false;
                e = Find(info.m_HashId, true);
                if (!raft) /* vlot : UpdateRaft */
                    ClaimLoose(info, *e);
            }
            e->m_Loose = true;
            e->m_Actor = info.m_Actor;
            e->m_SeenFrame = s_Frames;
            return true;
        }

        /* Wie is leidend voor dit losse voorwerp ? `follow` : wat de gewone regel (afstand, bail) zegt. */
        bool UpdateLoose(const coop::game::ActorInfo& info, Entry& e, bool fresh, bool follow, int localId) {
            const bool remoteClaim = fresh && e.m_RemoteClaim;
            const bool inHands = InHands(info.m_Pos);
            if (!inHands)
                e.m_KeepInHands = false;
            if (e.m_Claimed) {
                if (Distance(info.m_Pos, e.m_MoveRef) > LooseStill) {
                    std::memcpy(e.m_MoveRef, info.m_Pos, sizeof(e.m_MoveRef));
                    e.m_MovedAtUs = s_PositionNowUs;
                }
                const bool taking = e.m_TakenAtUs != 0 && s_PositionNowUs - e.m_TakenAtUs < LooseTakeUs;
                const bool idle = !inHands && s_PositionNowUs - e.m_MovedAtUs > LooseIdleUs;
                if (remoteClaim && !taking && (e.m_RemoteFrom < localId || idle)) {
                    /* Allebei tegelijk : het kleinste nummer gaat voor, tenzij het bij hem al stilligt. */
                    e.m_Claimed = false;
                    e.m_KeepInHands = inHands;
                    LogLoose(info, "ook door de ander verplaatst, die gaat voor");
                } else if (!inHands && s_PositionNowUs - (e.m_MovedAtUs > s_WorldResumedUs ? e.m_MovedAtUs : s_WorldResumedUs) > LooseRestUs) {
                    /* (in een menu hangt een worp of een voorwerp aan Magnesis stil in de lucht : dat telt niet als liggen) */
                    e.m_Claimed = false;
                    e.m_Placed = !remoteClaim;
                    coop::game::GetActorMtx(info.m_Actor, e.m_PlacedMtx);
                    e.m_Unsettled = remoteClaim;
                    e.m_SettledAtUs = 0;
                    e.m_SentAtUs = 0; /* eindplaats meteen melden, zonder claim */
                    LogLoose(info, "ligt stil, leiding losgelaten");
                    return remoteClaim;
                } else {
                    return false;
                }
            }
            /* De ander heeft het neergezet en het komt hier toch omhoog : onze speler tilt het op. Zwaartekracht doet dat
               nooit, dus niet wachten tot de ander loslaat (anders trokken wij het uit zijn handen). */
            if (fresh && !LooseFar(info.m_Pos) && (remoteClaim || e.m_Unsettled) && e.m_Reached && !e.m_KeepInHands
                && s_PositionNowUs - e.m_RemoteMovedAtUs > LooseIdleUs && info.m_Pos[1] > e.m_RemoteMtx[7] + LooseLift) {
                ClaimLoose(info, e);
                e.m_TakenAtUs = s_PositionNowUs;
                return false;
            }
            if (remoteClaim) {
                e.m_Unsettled = true;
                e.m_SettledAtUs = 0;
                return true;
            }
            if (e.m_Unsettled) {
                if (fresh)
                    return true;
                /* Geen nieuws meer : onze kopie blijft waar ze is. */
                e.m_Unsettled = false;
                e.m_ReleasedAtUs = s_PositionNowUs;
                std::memcpy(e.m_MoveRef, info.m_Pos, sizeof(e.m_MoveRef));
            }
            /* Net losgelaten na bijsturen : zakt het hier weg (andere ondergrond), dan is dat geen verplaatsing door onze
               speler. Anders nemen beide werelden om beurten de leiding en blijft het heen en weer gaan. */
            if (!inHands && e.m_ReleasedAtUs != 0 && s_PositionNowUs - e.m_ReleasedAtUs < LooseReleaseUs) {
                std::memcpy(e.m_MoveRef, info.m_Pos, sizeof(e.m_MoveRef));
                return follow;
            }
            if (Distance(info.m_Pos, e.m_MoveRef) > LooseStart) {
                ClaimLoose(info, e);
                return false;
            }
            return follow;
        }

        /* Volgende kopie : moet ze nu bijgestuurd worden ? `near` : ze ligt op de ontvangen plaats. */
        bool CorrectLoose(const coop::game::ActorInfo& info, Entry& e, bool near) {
            if (near)
                e.m_Reached = true;
            if (!e.m_Unsettled || e.m_KeepInHands)
                return false;
            if (e.m_RemoteClaim)
                return !near;
            if (near && e.m_SettledAtUs == 0)
                e.m_SettledAtUs = s_PositionNowUs;
            if (e.m_SettledAtUs != 0 && s_PositionNowUs - e.m_SettledAtUs > LooseSettleUs && (near || !LooseFar(info.m_Pos))) {
                e.m_Placed = near;
                std::memcpy(e.m_PlacedMtx, e.m_RemoteMtx, sizeof(e.m_PlacedMtx));
                e.m_Unsettled = false;
                e.m_ReleasedAtUs = s_PositionNowUs;
                std::memcpy(e.m_MoveRef, info.m_Pos, sizeof(e.m_MoveRef));
                LogLoose(info, "op de plaats van de andere speler gelegd");
                return false;
            }
            return !near;
        }

        /* Passe « position », a chaque image : suit la copie de l'autre joueur ou envoie la notre. */
        /*
         * NOTES 6.23 : objet d'enigme (sanctuaires, Creatures divines, et objets mobiles du monde) : objet de carte
         * DgnObj_* ou FldObj_* (ou nom de puzzle_names::IsExtraMovable, NOTES 6.30 : boules AncientBall, caisses de metal,
         * boules electriques...) dont le corps principal est dynamique (bloc, boule, caisse... : un objet qu'on deplace).
         * Les objets animes par le jeu (portes, ascenseurs : corps Keyframed) ne sont pas pris : chaque monde les
         * anime d'apres ses interrupteurs, que les objets partages actionnent des deux cotes. Un objet deja suivi le
         * reste meme si son corps change un moment de type (tenu par le magnetisme, fige par Stasis...).
         */
        bool IsPuzzleObject(const coop::game::ActorInfo& info) {
            if (!coop::config::g_PuzzlePos || coop::puzzle_names::IsLever(info.m_Name))
                return false;
            if (coop::puzzle_names::IsRaft(info.m_Name))
                return coop::config::g_RaftSync && IsTrackedLoose(info);
            if (std::strncmp(info.m_Name, "DgnObj_", 7) != 0 && std::strncmp(info.m_Name, "FldObj_", 7) != 0
                && !coop::puzzle_names::IsExtraMovable(info.m_Name))
                return false;
            if (coop::puzzle_names::IsLooseWorldObject(info.m_Name))
                return IsTrackedLoose(info);
            if (Find(info.m_HashId, false) != nullptr)
                return true;
            const float dx = info.m_Pos[0] - s_PlayerPos[0], dy = info.m_Pos[1] - s_PlayerPos[1], dz = info.m_Pos[2] - s_PlayerPos[2];
            if (dx * dx + dy * dy + dz * dz > PuzzleRadius * PuzzleRadius)
                return false;
            if (coop::game::GetActorMotionType(info.m_Actor) != 0)
                return false;
            /* Een regel per voorwerp : herhalingen verbruikten de hele voorraad regels voor de eerste schrijn. */
            static std::uint32_t s_PuzzleLogged[256] = {};
            static int s_PuzzleLogs = 0;
            std::uint32_t& logged = s_PuzzleLogged[info.m_HashId % 256];
            if (logged != info.m_HashId && s_PuzzleLogs++ < 300)
                Logging.Log("[botw-coop] raadselobject : %s %08x gevolgd (dynamisch lichaam) op (%.1f, %.1f, %.1f)", info.m_Name,
                    info.m_HashId, static_cast<double>(info.m_Pos[0]), static_cast<double>(info.m_Pos[1]),
                    static_cast<double>(info.m_Pos[2]));
            logged = info.m_HashId;
            return true;
        }

        constexpr std::uint64_t BothHitUs = 20000000; /* zoals AGGRO_HIT in relay.py */

        bool SendWant(const coop::game::ActorInfo& info, SeqMsg& w, int slot) {
            w.m_Hash = info.m_HashId;
            w.m_StageRevision = s_StageRevision;
            w.m_Slot = slot;
            w.m_Want = true;
            w.m_Boss = coop::aggro_rules::IsHeavyBoss(info.m_Name);
            return g_SeqOutgoing.Push(w);
        }

        /* Mag dit dier (nog) gelijk lopen met dat van de partner ? */
        bool ShareAnimal(const coop::game::ActorInfo& info, float dist, bool horse) {
            int life = 0;
            if (!coop::game::GetActorLifeValue(info.m_Actor, life)) {
                if (!horse)
                    return false;
                life = 1; /* of een paard zijn leven zo bewaart is niet gemeten */
            }
            Entry* e = Find(info.m_HashId, dist <= coop::animal_rules::Radius);
            if (e == nullptr)
                return false;
            const std::uint32_t id = coop::game::GetActorId(info.m_Actor);
            if (!e->m_Animal || e->m_LifeId != id) {
                e->m_Animal = true;
                e->m_LifeId = id;
                e->m_LastLife = -1;
                e->m_Released = false;
                e->m_InHands = false;
            }
            /* Een paard blijft bij ons leidend als we erbij staan : zo volgt de ander tot het moment van opstappen. */
            const bool inHands = horse && coop::wild_horse_rules::InHands(e->m_InHands, dist);
            const bool taking = inHands && !e->m_InHands;
            e->m_InHands = inHands;
            const bool release = !e->m_Released && coop::animal_rules::Release(horse ? coop::animal_rules::Radius : dist, e->m_LastLife, life);
            e->m_LastLife = life;
            if (release || taking) {
                e->m_Released |= release;
                static coop::log_budget::Budget s_ReleaseLogs { 100 };
                if (s_ReleaseLogs.Allow())
                    Logging.Log("[botw-coop] dier : %s %08x is nu van ons (%.0f m, leven %d)%s", info.m_Name, info.m_HashId,
                        static_cast<double>(dist), life, e->m_Following ? ", volgde de partner" : "");
                if (Tracked* t = TrackedByHash(info.m_HashId)) {
                    /* Een geweigerde schrik- of valanimatie alsnog spelen, anders blijft het dier staan. */
                    if (e->m_Following)
                        for (int s = 0; s < SeqSlots; s++)
                            ReplayBlocked(info, t, s);
                    t->m_Following.store(false, std::memory_order_release);
                }
                e->m_Following = false;
            }
            return !e->m_Released && dist <= coop::animal_rules::Radius;
        }

        /* Alles waar OnActorPos iets mee kan : schoten van Guardians, vijanden, dieren en wilde paarden, en voorwerpen die op een
           andere plek kunnen komen te liggen. */
        bool HasSharedPos(const char* name) {
            return coop::game::IsEnemyName(name) || IsGuardianShot(name) || coop::animal_rules::IsShared(name)
                || coop::wild_horse_rules::KindOf(name) != coop::wild_horse_rules::Kind::None || coop::puzzle_names::IsRaft(name)
                || std::strncmp(name, "DgnObj_", 7) == 0 || std::strncmp(name, "FldObj_", 7) == 0 || coop::puzzle_names::IsExtraMovable(name);
        }

        bool OnActorPos(const coop::game::ActorInfo& info, void* context) {
            if (coop::game::ActorInfo numbered = info; Numbered(numbered))
                return OnActorPos(numbered, context);
            if (IsGuardianShot(info.m_Name)) {
                /* Les rayons au repos sont en (0, 0, 0) (essai gl3 : 11 chez J1 des le chargement, une reserve
                   creee avec les Gardiens) ; seul un rayon tire a une vraie position. */
                const float a = std::fabs(info.m_Pos[0]) + std::fabs(info.m_Pos[1]) + std::fabs(info.m_Pos[2]);
                if (a < 1.0f || s_BeamCount >= MaxBeams)
                    return false;
                s_Beams[s_BeamCount].m_Actor = info.m_Actor;
                std::memcpy(s_Beams[s_BeamCount].m_Pos, info.m_Pos, sizeof(info.m_Pos));
                s_BeamCount++;
                return false;
            }
            if (info.m_HashId == 0 || info.m_Name == nullptr)
                return false;
            const bool animal = coop::config::g_AnimalPos && (coop::animal_rules::IsShared(info.m_Name)
                || (coop::config::g_Pets && coop::animal_rules::IsPet(info.m_Name)) || coop::wild_horses::IsShared(info));
            const bool horse = animal && coop::wild_horse_rules::KindOf(info.m_Name) != coop::wild_horse_rules::Kind::None;
            const bool enemy = animal || std::strncmp(info.m_Name, "Enemy_", 6) == 0; /* een dier loopt langs dezelfde weg */
            const auto& stage = *static_cast<const coop::game::LoadedStage*>(context);
            if (enemy && (coop::presence_rules::IsDragon(info.m_Name) || coop::flags::IsQuestLocalEnemy(info.m_HashId, stage.m_Key)))
                return false;
            if ((animal || !enemy) && coop::rune_share::Owns(info.m_HashId)) {
                /* Magnesis of Stasis : die regelt de plek. Oude standen vergeten, anders trekt een kopie straks nog terug. */
                if (Entry* e = Find(info.m_HashId, false))
                    *e = {};
                return false;
            }
            if (enemy ? !coop::config::g_EnemyPos : !IsPuzzleObject(info))
                return false;
            if (const Dying* d = enemy ? DyingFor(info.m_HashId) : nullptr; d != nullptr && d->m_GoneUs == 0
                && (d->m_From != 0 || IsFollowingPartner(info.m_HashId))) {
                /* Onze kopie sterft zelf : niet meer verplaatsen, en geen animaties van de partner erdoorheen. */
                if (Tracked* t = TrackedByHash(info.m_HashId))
                    t->m_Following.store(false, std::memory_order_release);
                return false;
            }
            const float dx = info.m_Pos[0] - s_PlayerPos[0], dy = info.m_Pos[1] - s_PlayerPos[1], dz = info.m_Pos[2] - s_PlayerPos[2];
            const float dist = std::sqrt(dx * dx + dy * dy + dz * dz);
            if (coop::game::GetActorState(info.m_Actor) != 1)
                return false;
            if (animal && !ShareAnimal(info, dist, horse)) {
                /* Los, of te ver : zijn eigen AI mag alles weer. */
                if (Tracked* t = TrackedByHash(info.m_HashId))
                    t->m_Following.store(false, std::memory_order_release);
                if (Entry* e = Find(info.m_HashId, false))
                    e->m_Following = false;
                return false;
            }
#ifdef COOP_TEST_KIT
            if (enemy && !animal && dist < s_KitNearDist) {
                s_KitNearDist = dist;
                s_KitNear = info;
            }
#endif
            if (enemy && coop::solo_rules::IsSolo(info.m_Name)) {
                /* Eigen exemplaar : geen plek, leiding of animatie delen. Alleen bijhouden of hij vecht (IsFighting), en dat zijn
                   schoten van hem zijn. */
                if (dist <= PosRadius) {
                    if (coop::config::g_EnemyAnim != 0)
                        Track(info.m_HashId, coop::game::GetActorASList(info.m_Actor), false, s_Frames);
                    NoteGuardian(info, false);
                }
                return false;
            }
            const bool raft = !enemy && coop::puzzle_names::IsRaft(info.m_Name);
            const bool loose = raft || (!enemy && coop::puzzle_names::IsLooseWorldObject(info.m_Name));
            Entry* looseEntry = loose ? Find(info.m_HashId, false) : nullptr;
            const bool claimed = looseEntry != nullptr && looseEntry->m_Claimed; /* leidend tot het stilligt, ook ver weg */
            const float followRadius = loose ? PosRadius : PuzzleRadius;
            /* Voorwerp dat goed ligt : ook van 40 tot 150 m blijven melden, voor wie later binnenkomt of dan pas in de
               buurt komt. */
            const bool keep = looseEntry != nullptr && looseEntry->m_Placed && dist <= PosRadius;
            const bool held = looseEntry != nullptr && !claimed && dist <= PosRadius
                && (dist > PuzzleRadius || (looseEntry->m_FarAtUs != 0 && s_PositionNowUs - looseEntry->m_FarAtUs < LooseArriveUs));
            if (held)
                HoldFarLoose(info, *looseEntry);
            /* Objets d'enigme : seulement pres de nous (la table est partagee avec les ennemis), sauf si la copie de l'autre,
               fraiche, est pres de nous : la notre a pu s'eloigner et doit pouvoir etre recalee (relecture Codex). */
            if (!enemy && dist > PuzzleRadius && !claimed && !keep) {
                const Entry* r = Find(info.m_HashId, false);
                if (r == nullptr || !PositionFresh(r->m_RemoteAtUs))
                    return false;
                const float rx = r->m_RemoteMtx[3] - s_PlayerPos[0], ry = r->m_RemoteMtx[7] - s_PlayerPos[1], rz = r->m_RemoteMtx[11] - s_PlayerPos[2];
                if (rx * rx + ry * ry + rz * rz > followRadius * followRadius)
                    return false;
            }
            if (dist > PosRadius && !claimed) {
                /* Notre copie est loin, mais celle de l'autre joueur peut etre pres de nous : un ennemi
                   qui se deplace beaucoup (Gardien mobile, essai gd2) partait d'un cote chez l'un, d'un
                   autre chez l'autre, et n'etait plus jamais recale. On le suit alors aussi. */
                const Entry* r = Find(info.m_HashId, false);
                if (r == nullptr || !PositionFresh(r->m_RemoteAtUs))
                    return false;
                const float rx = r->m_RemoteMtx[3] - s_PlayerPos[0], ry = r->m_RemoteMtx[7] - s_PlayerPos[1], rz = r->m_RemoteMtx[11] - s_PlayerPos[2];
                if (rx * rx + ry * ry + rz * rz > PosRadius * PosRadius)
                    return false;
                static int s_FarLogs = 0;
                if (s_FarLogs++ < 20)
                    Logging.Log("[botw-coop] vijandpositie : %s %08x, onze kopie op %.1f m maar die van J%d is dicht bij ons : gevolgd",
                        info.m_Name, info.m_HashId, static_cast<double>(dist), r->m_RemoteFrom);
            }
            Entry* e = Find(info.m_HashId, true);

            const bool fresh = PositionFresh(e->m_RemoteAtUs);
            const int localId = coop::session::g_LocalId;
            /* L'autre fait foi s'il est nettement plus pres de l'ennemi ; a egalite, le plus petit identifiant.
               Role garde a egalite : celui qui suit continue tant que l'autre n'est pas nettement plus loin.
               Sans cela, deux joueurs a la meme distance se passaient le role plusieurs fois par seconde
               (essai gd4, Gardien mobile : 29,0 / 29,4 m contre 27,1 m). Deux copies suivies a la fois
               s'arretent seules : celui qui suit n'envoie rien, donc apres ~3 s plus rien n'est « frais ». */
            /* Entree : l'autre plus pres de 2 m, ou egalite et plus petit identifiant ; sortie : nous plus
               pres de 4 m (gd5 : un seul seuil a 2 m faisait encore basculer le joueur 2). */
            bool follow = fresh && (e->m_RemoteDist < dist - PosHysteresis
                || (e->m_RemoteDist <= dist + PosHysteresis && e->m_RemoteFrom < localId)
                || (e->m_Following && e->m_RemoteDist <= dist + 2.0f * PosHysteresis));
            /* Les deux se suivaient l'un l'autre (essai gl4, Gardien a ~11 et ~13 m : chacun comparait sa
               distance a une distance perimee de l'autre, celui qui suit n'envoyant plus rien ; plus personne
               ne faisait foi pendant ~3 s). Si l'autre annonce qu'il suit (EDST recent), le plus petit
               identifiant fait foi. */
            const bool remoteFollows = e->m_RemoteFollowing && PositionFresh(e->m_RemoteDistAtUs);
            if (follow && remoteFollows && localId < e->m_RemoteFrom)
                follow = false;
            /* Serveur arbitre (NOTES 6.00) : s'il a donne un bail recent pour cet ennemi, c'est lui qui decide.
               Les deux jeux suivent la meme decision ; la regle locale ci-dessus ne sert plus qu'avec un relais
               plus ancien ou sans nouvelles du serveur depuis ~3 s. On ne suit que si la copie de l'autre est fraiche. */
            const bool leased = PositionFresh(e->m_LeaseAtUs);
            if (leased)
                follow = e->m_LeaseOwner != localId && fresh;
            if (horse && e->m_InHands)
                follow = false;
            /* L'autre fait foi d'apres le serveur mais sa copie n'est pas encore arrivee (juste apres un changement de
               main) : notre IA garde la main en attendant, mais on n'envoie pas notre position comme si on faisait foi ;
               on annonce seulement notre distance (relecture Gemini). */
            /* Objet d'enigme dont notre copie est hors de portee (on n'arrive ici que si celle de l'autre, fraiche, est pres
               de nous) : on suit toujours. Sinon, ayant le bail, on envoyait la position de notre copie partie a plus de
               100 m (essai pz2, boules du sanctuaire 005), et le serveur, qui mesure depuis cette position, nous le
               laissait. En n'envoyant plus que notre distance, le bail passe a l'autre. */
            if (!enemy && dist > PuzzleRadius && !keep)
                follow = true;
            if (raft)
                follow = UpdateRaft(info, *e, fresh, follow, localId);
            else if (loose)
                follow = UpdateLoose(info, *e, fresh, follow, localId);
            const bool waitingForOwner = leased && e->m_LeaseOwner != localId && !fresh && !e->m_Claimed;
            if (coop::config::g_EnemyAnim != 0 && enemy) {
                Tracked* t = Track(info.m_HashId, coop::game::GetActorASList(info.m_Actor), follow, s_Frames);
                const bool takingOver = !follow && e->m_Following;
                for (int s = 0; s < SeqSlots; s++) {
                    if (takingOver)
                        ReplayBlocked(info, t, s);
                    if (follow && t->m_Want[s].Count() != t->m_WantSent[s]) {
                        SeqMsg w;
                        std::uint32_t wanted = 0;
                        if (t->m_Want[s].Read(w.m_Name, wanted) && (w.m_Name[0] == '\0' || SendWant(info, w, s)))
                            t->m_WantSent[s] = wanted;
                    }
                    if (!follow && !waitingForOwner)
                        e->m_PlayedSeqCount[s] = e->m_RemoteSeqCount[s]; /* van voor onze beurt : later niet alsnog spelen */
                    if (!follow) {
                        /* Notre copie fait foi : annoncer la derniere sequence demarree, s'il y en a une nouvelle.
                           File pleine ou ecriture en cours : on reessaie a l'image suivante (rien n'est marque
                           annonce tant que l'envoi n'est pas en file ; relecture adversaire Codex). */
                        SeqMsg m;
                        m.m_StageRevision = s_StageRevision;
                        std::uint32_t count = 0;
                        if (t->m_Seq[s].Count() != t->m_SeqSent[s] && t->m_Seq[s].Read(m.m_Name, count)) {
                            m.m_Hash = info.m_HashId;
                            m.m_Slot = s;
                            if (m.m_Name[0] == '\0') {
                                t->m_SeqSent[s] = count;
                            } else if (g_SeqOutgoing.Push(m)) {
                                s_SeqSent++;
                                t->m_SeqSent[s] = count;
                            }
                        }
                    } else if (e->m_RemoteSeqCount[s] != e->m_PlayedSeqCount[s] && e->m_RemoteSeq[s][0] != '\0') {
                        /* Copie suivie : rejouer la sequence annoncee par celui qui fait foi, dans le meme creneau. */
                        e->m_PlayedSeqCount[s] = e->m_RemoteSeqCount[s];
                        s_ReplayList.store(t->m_List.load(std::memory_order_relaxed), std::memory_order_release);
                        const bool ok = coop::game::PlayActorSequence(info.m_Actor, e->m_RemoteSeq[s], s);
                        s_ReplayList.store(0, std::memory_order_release);
                        s_SeqPlayed++;
                        if (LogAllSeq || s_SeqPlayed <= 40 || s_SeqPlayed % 100 == 0)
                            Logging.Log("[botw-coop] vijandanimatie : %s %08x speelt \"%s\" slot %d opnieuw af (gemeld door J%d)%s, nr.%lu",
                                info.m_Name, info.m_HashId, e->m_RemoteSeq[s], s, e->m_RemoteFrom, ok ? "" : " GEWEIGERD", s_SeqPlayed);
                    }
                }
            }
            if (follow != e->m_Following) {
                e->m_Following = follow;
                s_RoleChanges++;
                if (follow && enemy && coop::config::g_EnemyAnim != 0 && coop::game::GetActorASList(info.m_Actor) != 0) {
                    /* "None" : onze AI heeft nog niets gevraagd. De server vult dit alleen in als hij nog niets van ons weet. */
                    SeqMsg w;
                    std::strcpy(w.m_Name, "None");
                    SendWant(info, w, 0);
                }
                if (s_PosLogs++ < 60)
                    Logging.Log("[botw-coop] vijandpositie : %s %08x, %s (wij op %.1f m, J%d op %.1f m)",
                        info.m_Name, info.m_HashId, follow ? "we volgen de kopie van de andere speler" : "onze kopie is leidend",
                        static_cast<double>(dist), e->m_RemoteFrom, static_cast<double>(e->m_RemoteDist));
            }
            /*
             * Alleen boos op de partner : de server gaf hem de leiding. De server zegt dat elke seconde opnieuw en haalt
             * de leiding zelf weg bij wie laadt, dood is of wegvalt ; zonder dat bericht is dit na 3 s voorbij en doet de
             * vijand weer gewoon. Sloegen wij hem allebei kort geleden, dan mag hij ons allebei raken (relay.py, AGGRO_HIT).
             */
            const auto recent = [](std::uint64_t at) { return at != 0 && s_PositionNowUs - at < BothHitUs; };
            const bool both = recent(e->m_OurHitUs) && recent(e->m_RemoteHitUs);
            const bool dead = enemy && e->m_DeadUs != 0 && coop::presence_rules::DeathCounts(info.m_Name); /* gaat zo weg (RemoveDead) */
            const bool harmless = dead || (enemy && coop::config::g_PartnerEnemySafe && (leased ? e->m_LeaseOwner != localId : follow) && !both);
            if (harmless)
                NoteHarmless(info.m_Actor);
            if (harmless != e->m_Harmless) {
                e->m_Harmless = harmless;
                static int s_HarmlessLogs = 0;
                if (s_HarmlessLogs++ < 200)
                    Logging.Log("[botw-coop] vijanddoel : %s %08x %s", info.m_Name, info.m_HashId,
                        harmless ? "alleen boos op de partner, raakt ons niet" : both ? "boos op ons allebei" : "mag ons raken");
            }
            NoteGuardian(info, coop::config::g_PartnerEnemySafe ? harmless : follow);
            (follow ? s_FollowedNow : s_LeadNow)++;

            /* Los voorwerp ver weg dat bij ons niet goed ligt : ook geen afstand melden, anders geeft de server ons de
               leiding en meldt niemand de plaats nog. */
            const bool silent = loose && !e->m_Claimed && !e->m_Placed && dist > PuzzleRadius;
            if (!silent && (follow || waitingForOwner) && (s_PositionNowUs - e->m_DistSentAtUs >= PosKeepAliveUs || e->m_DistSentAtUs == 0)) {
                /* Celui qui suit annonce sa distance (EDST) : l'autre compare a une valeur a jour. */
                PosMsg dm;
                dm.m_StageRevision = s_StageRevision;
                dm.m_Hash = info.m_HashId;
                dm.m_Dist = dist;
                dm.m_DistOnly = true;
                if (g_PosOutgoing.Push(dm))
                    e->m_DistSentAtUs = s_PositionNowUs;
            }
            if (!follow && !waitingForOwner)
                e->m_DistSentAtUs = 0; /* au prochain passage a « suivre », annonce immediate */
            if (waitingForOwner)
                return false;

            if (follow) {
                const float ex = e->m_RemoteMtx[3] - info.m_Pos[0], ey = e->m_RemoteMtx[7] - info.m_Pos[1], ez = e->m_RemoteMtx[11] - info.m_Pos[2];
                const float gap = std::sqrt(ex * ex + ey * ey + ez * ez);
                /* Objet d'enigme : une rotation seule (planche, bloc qui pivote) compte aussi (relecture Codex). */
                bool turned = false;
                if (!enemy) {
                    float mtxNow[12];
                    coop::game::GetActorMtx(info.m_Actor, mtxNow);
                    for (int k : { 0, 1, 2, 4, 5, 6, 8, 9, 10 })
                        if (std::fabs(mtxNow[k] - e->m_RemoteMtx[k]) > (raft ? RaftTurn : PuzzleTurnTolerance))
                            turned = true;
                }
                if (!std::isfinite(gap))
                    return false;
                const bool near = gap < (raft ? RaftDeadZone : PosDeadZone) && !turned;
                if (loose && !raft ? !CorrectLoose(info, *e, near) : near)
                    return false;
                float mtx[12];
                std::memcpy(mtx, e->m_RemoteMtx, sizeof(mtx));
                const float fraction = enemy ? s_EnemyCorrection.Fraction(gap) : (gap < PosSnap ? 0.3f : 1.0f);
                if (fraction <= 0.0f)
                    return false;
                if (fraction < 1.0f) {
                    mtx[3] = info.m_Pos[0] + ex * fraction;
                    mtx[7] = info.m_Pos[1] + ey * fraction;
                    mtx[11] = info.m_Pos[2] + ez * fraction;
                }
                int rc = enemy ? coop::game::SetEnemyCharacterTransform(info.m_Actor, mtx)
                               : coop::game::SetActorCharacterPos(info.m_Actor, mtx, false);
                if (enemy && rc == 0)
                    return false; /* Ragdoll local actif : reprendre au prochain releve. */
                /* Donnees inattendues pour la routine native : ancien chemin (corps sondes du controleur). */
                if (enemy && (rc == -1 || rc == -3))
                    rc = coop::game::SetActorCharacterPos(info.m_Actor, mtx, false);
                /* Sans controleur de personnage (rc -2 : Gardiens, essai gd1) : corps principal
                   Actor::mMainBody (+0x190), comme pour le Link du partenaire. rc 100+n = corps. */
                if (rc == -2) {
                    const int body = coop::game::SetActorBodyTransform(info.m_Actor, mtx);
                    rc = body == 0 ? 100 : -100 + body;
                }
                s_PosApplied++;
                if (s_PosApplied <= 10 || s_PosApplied % 300 == 0)
                    Logging.Log("[botw-coop] vijandpositie : %s %08x teruggebracht naar de kopie van J%d, verschil %.2f m (rc=%d), nr.%lu",
                        info.m_Name, info.m_HashId, e->m_RemoteFrom, static_cast<double>(gap), rc, s_PosApplied);
                return false;
            }

            float pos[3] = { info.m_Pos[0], info.m_Pos[1], info.m_Pos[2] };
            float mtxNow[12];
            coop::game::GetActorMtx(info.m_Actor, mtxNow);
            if (loose && e->m_Placed) {
                /* Ver weg de plaats melden waar het hoort, niet waar onze kopie intussen naartoe zakt. */
                if (held) {
                    std::memcpy(mtxNow, e->m_PlacedMtx, sizeof(mtxNow));
                    for (int k = 0; k < 3; k++)
                        pos[k] = mtxNow[4 * k + 3];
                } else {
                    std::memcpy(e->m_PlacedMtx, mtxNow, sizeof(mtxNow));
                }
            }
            bool moved = Distance(pos, e->m_SentPos) > PosMinMove;
            constexpr int RotIdx[9] = { 0, 1, 2, 4, 5, 6, 8, 9, 10 };
            /* Objet d'enigme : une rotation seule compte aussi comme un mouvement (relecture Codex). */
            if (!enemy && !moved)
                for (int k = 0; k < 9; k++)
                    if (std::fabs(mtxNow[RotIdx[k]] - e->m_SentRot[k]) > PuzzleTurnTolerance)
                        moved = true;
#ifdef COOP_TEST_KIT
            if (enemy && moved)
                s_KitMoved += Distance(pos, e->m_SentPos);
#endif
            /* 5 envois par seconde au plus quand l'ennemi bouge, 1 par seconde sinon. */
            const auto sinceSent = s_PositionNowUs - e->m_SentAtUs;
            if (e->m_SentAtUs == 0 || (moved && sinceSent >= PosMoveIntervalUs) || sinceSent >= PosKeepAliveUs) {
                PosMsg msg;
                msg.m_StageRevision = s_StageRevision;
                msg.m_Hash = info.m_HashId;
                msg.m_Dist = e->m_Claimed ? 0.0f : (loose && dist < 0.01f ? 0.01f : dist);
                std::memcpy(msg.m_Mtx, mtxNow, sizeof(msg.m_Mtx));
                if (g_PosOutgoing.Push(msg)) {
                    for (int k = 0; k < 9; k++)
                        e->m_SentRot[k] = mtxNow[RotIdx[k]];
                    std::memcpy(e->m_SentPos, pos, sizeof(e->m_SentPos));
                    e->m_SentAtUs = s_PositionNowUs;
                    s_PosSent++;
                }
            }
            return false;
        }

    }

    void Install() {
        DrownTestHook::InstallAtOffset(DrownTest);
    }

    void OnFrame() {
        s_Frames++;
        s_FrameNow.store(s_Frames, std::memory_order_relaxed);
        auto stage = coop::game::ReadLoadedStage();
        const bool sameVisit = s_StageRevision == stage.m_Revision;
        const bool ready = stage.m_Revision != 0;
        if (!sameVisit) {
            s_StageRevision = stage.m_Revision;
            for (auto& entry : s_Entries)
                entry = {};
            for (auto& d : s_Dying)
                d = {};
        }
        {
            coop::game::WorldState world {};
            static WorldPulse s_Pulse;
            const auto nowMs = coop::clock::NowMs();
            const bool stopped = coop::game::ReadWorld(world) && s_Pulse.Update(nowMs, stage.m_Revision, world.m_Time, world.m_BloodMoonTimer);
            s_PulseMs.store(nowMs, std::memory_order_relaxed);
            if (stopped)
                s_WorldResumedUs = coop::clock::NowUs();
            if (s_WorldStopped.exchange(stopped, std::memory_order_relaxed) != stopped) {
                static int s_StopLogs = 0;
                if (s_StopLogs++ < 200)
                    Logging.Log("[botw-coop] vijanden : onze wereld %s (klok %.3f), %d gezaghebbend bij ons, %d gevolgd",
                        stopped ? "staat stil, de ander mag leiden" : "loopt weer", static_cast<double>(world.m_Time), s_LeadNow, s_FollowedNow);
            }
#ifdef COOP_TEST_KIT
            /* Proef : loopt de klok in een tussenfilm, bij game over en in een shrine, en bewegen de vijanden dan ? */
            static std::uint64_t s_KitMs = 0;
            if (nowMs - s_KitMs >= 1000) {
                s_KitMs = nowMs;
                Logging.Log("[botw-coop] vijandproef : bezoek %lu klok %.3f maan %.3f stil %d, %d gezaghebbend, %d gevolgd, %lu correcties, bewogen %.2f m",
                    stage.m_Revision, static_cast<double>(world.m_Time), static_cast<double>(world.m_BloodMoonTimer), stopped, s_LeadNow,
                    s_FollowedNow, s_PosApplied, static_cast<double>(s_KitMoved));
                s_KitMoved = 0.0f;
            }
#endif
        }
        s_PositionNowUs = coop::clock::NowUs();
        s_EnemyCorrection = PositionCorrection::ForElapsed(
            ready && sameVisit && s_LastPositionUpdateUs != 0 ? s_PositionNowUs - s_LastPositionUpdateUs : 0);
        s_LastPositionUpdateUs = ready ? s_PositionNowUs : 0;

        /* Positions : a chaque image. */
        PosMsg pm;
        for (int n = 0; n < 64 && g_PosIncoming.Pop(pm); n++) {
            if (!ready || pm.m_StageRevision != s_StageRevision || coop::flags::IsQuestLocalEnemy(pm.m_Hash, stage.m_Key))
                continue;
            /* Un bail ne cree pas d'entree (la table est partagee avec les vies) : l'entree vient de notre releve
               ou d'un EMTX ; le serveur rappelle chaque bail une fois par seconde. */
            Entry* e = Find(pm.m_Hash, !pm.m_Lease && !coop::night_enemies::KnownWithoutActor(pm.m_Hash));
            if (e == nullptr)
                continue;
            if (pm.m_Lease) {
                /* Un bail plus ancien qu'un bail encore valable est ignore (garde-fou). Si le notre est perime, tout bail
                   est accepte : le serveur a pu redemarrer et recompter depuis 1 (relecture Codex). */
                const bool current = PositionFresh(e->m_LeaseAtUs);
                if (current && pm.m_Epoch < e->m_LeaseEpoch)
                    continue;
                static int s_LeaseLogs = 0;
                if ((e->m_LeaseOwner != pm.m_FromId || e->m_LeaseAtUs == 0) && s_LeaseLogs++ < 40)
                    Logging.Log("[botw-coop] vijandpositie : %08x, de server geeft de leiding aan J%d (lease nr.%u)", pm.m_Hash, pm.m_FromId,
                        pm.m_Epoch);
                /* Leiding van ons naar een ander : zijn laatste plaats is van voor onze beurt, wachten op een nieuwe. */
                if (current && !e->m_Loose && e->m_LeaseOwner == coop::session::g_LocalId && pm.m_FromId != e->m_LeaseOwner)
                    e->m_RemoteAtUs = 0;
                e->m_LeaseOwner = pm.m_FromId;
                e->m_LeaseEpoch = pm.m_Epoch;
                e->m_LeaseAtUs = s_PositionNowUs;
                continue;
            }
            e->m_RemoteDist = pm.m_Dist;
            e->m_RemoteFrom = pm.m_FromId;
            e->m_RemoteDistAtUs = s_PositionNowUs;
            e->m_RemoteFollowing = pm.m_DistOnly;
            e->m_RemoteClaim = !pm.m_DistOnly && pm.m_Dist == 0.0f;
            if (pm.m_DistOnly)
                continue; /* EDST : l'autre suit notre copie ; sa matrice n'a pas de sens */
            /* Los voorwerp op een andere plaats gemeld : onze kopie moet erheen (UpdateLoose). */
            const float newPos[3] = { pm.m_Mtx[3], pm.m_Mtx[7], pm.m_Mtx[11] };
            const float oldPos[3] = { e->m_RemoteMtx[3], e->m_RemoteMtx[7], e->m_RemoteMtx[11] };
            /* Na een onderbreking telt het eerste bericht altijd als nieuw : intussen kan onze kopie verplaatst zijn. */
            bool changed = !PositionFresh(e->m_RemoteAtUs) || Distance(newPos, oldPos) > PosMinMove;
            for (int k : { 0, 1, 2, 4, 5, 6, 8, 9, 10 })
                changed = changed || std::fabs(pm.m_Mtx[k] - e->m_RemoteMtx[k]) > PuzzleTurnTolerance;
            if (changed) {
                e->m_Unsettled = true;
                e->m_Reached = e->m_Placed = false;
                e->m_SettledAtUs = 0;
                e->m_RemoteMovedAtUs = s_PositionNowUs;
            }
            std::memcpy(e->m_RemoteMtx, pm.m_Mtx, sizeof(e->m_RemoteMtx));
            e->m_RemoteAtUs = s_PositionNowUs;
        }
        /* Losse voorwerpen die het spel heeft weggeladen : plaats in de gedeelde tabel vrijgeven. */
        if (s_Frames % 300 == 0)
            for (auto& entry : s_Entries)
                if (entry.m_Loose && s_Frames - entry.m_SeenFrame > 300 && !PositionFresh(entry.m_RemoteAtUs))
                    entry = {};
        SeqMsg sm;
        for (int n = 0; n < 64 && g_SeqIncoming.Pop(sm); n++) {
            if (!ready || sm.m_StageRevision != s_StageRevision || coop::flags::IsQuestLocalEnemy(sm.m_Hash, stage.m_Key))
                continue;
            if (sm.m_Slot < 0 || sm.m_Slot >= SeqSlots || coop::wild_horses::NoteTaken(sm.m_Hash, sm.m_Name))
                continue;
            if (sm.m_Slot == 0)
                coop::night_enemies::NoteSequence(sm.m_Hash, sm.m_Name);
            Entry* e = Find(sm.m_Hash, !coop::night_enemies::KnownWithoutActor(sm.m_Hash));
            if (e == nullptr)
                continue;
            char* dst = e->m_RemoteSeq[sm.m_Slot];
            std::memcpy(dst, sm.m_Name, sizeof(e->m_RemoteSeq[0]));
            dst[sizeof(e->m_RemoteSeq[0]) - 1] = '\0';
            e->m_RemoteSeqCount[sm.m_Slot]++;
        }
        coop::game::PlayerState player;
        s_HavePlayer = ready && coop::game::ReadPlayer(player);
        /* Ennemis et objets d'enigme ont chacun leur reglage (relecture Codex, NOTES 6.23) ; le tri est dans OnActorPos. */
        if (s_HavePlayer && coop::session::g_LocalId != 0 && (coop::config::g_EnemyPos || coop::config::g_PuzzlePos)) {
            std::memcpy(s_PlayerPos, player.m_Pos, sizeof(s_PlayerPos));
            s_BeamCount = s_GuardianCount = s_HarmlessCount = 0;
            s_FollowedNow = s_LeadNow = 0;
#ifdef COOP_TEST_KIT
            s_KitNearDist = 1.0e6f;
#endif
            coop::game::ForEachNamedActor(HasSharedPos, OnActorPos, &stage);
#ifdef COOP_TEST_KIT
            /* Proef : doet een nagespeelde klap van een gevolgde kopie onze speler pijn ? */
            static int s_HitLogs = 0;
            if (const int damage = coop::player_damage::g_KitDamage.exchange(0, std::memory_order_acq_rel);
                damage > 0 && s_KitNearDist < 1.0e6f && s_HitLogs++ < 300) {
                char seq[sizeof(SeqMsg::m_Name)] = "?";
                std::uint32_t count = 0;
                const bool followed = IsFollowingPartner(s_KitNear.m_HashId);
                if (const Entry* n = Find(s_KitNear.m_HashId, false); followed && n != nullptr)
                    std::memcpy(seq, n->m_RemoteSeq[0], sizeof(seq));
                else if (Tracked* t = TrackedByHash(s_KitNear.m_HashId))
                    t->m_Seq[0].Read(seq, count);
                Logging.Log("[botw-coop] schadeproef : %d kwart schade aan ons, dichtstbijzijnde vijand %s %08x op %.1f m (%s), laatste reeks \"%s\"",
                    damage, s_KitNear.m_Name, s_KitNear.m_HashId, static_cast<double>(s_KitNearDist),
                    followed ? "gevolgde kopie : nagespeelde klap" : "is leidend", seq);
            }
#endif
            HandleBeams();
            EndHarmless();
            if (s_Frames % 900 == 0 && (s_RoleChanges != 0 || s_FollowedNow + s_LeadNow != 0)) {
                s_RoleChangesTotal += s_RoleChanges;
                Logging.Log("[botw-coop] vijanden : overzicht %d gevolgd, %d gezaghebbend bij ons, %lu rolwisseling(en) sinds het vorige overzicht (%lu in totaal), %lu Guardian-straal/stralen verwijderd",
                    s_FollowedNow, s_LeadNow, s_RoleChanges, s_RoleChangesTotal, s_BeamsRemoved);
                s_RoleChanges = 0;
            }
        } else {
            s_HarmlessCount = 0;
            EndHarmless();
        }

#ifdef COOP_TEST_HIT_TRACE
        static std::uint32_t s_HitActions = 0;
        s_HitNowMs = coop::clock::NowMs();
        if (const auto n = coop::anim_state::g_LocalActions.load(std::memory_order_acquire); n != s_HitActions) {
            s_HitActions = n;
            s_HitActionMs = s_HitNowMs;
        }
        if (ready)
            coop::game::ForEachListedActor(TraceHit, nullptr);
#endif

        if (s_Frames % 6 != 0)
            return;
        coop::encounters::BeginPass(stage.m_Revision);
        if (!ready) {
            LifeMsg dropped;
            while (g_Incoming.Pop(dropped)) { }
            return;
        }
        static std::uint32_t s_Actions = 0;
        if (const auto n = coop::anim_state::g_LocalActions.load(std::memory_order_acquire); n != s_Actions) {
            s_Actions = n;
            s_ActionUs = coop::clock::NowUs();
        }
        LifeMsg in;
        for (int n = 0; n < 64 && g_Incoming.Pop(in); n++) {
            if (in.m_StageRevision != stage.m_Revision || coop::flags::IsQuestLocalEnemy(in.m_Hash, stage.m_Key))
                continue;
            Entry* e = Find(in.m_Hash, !coop::night_enemies::KnownWithoutActor(in.m_Hash));
            if (e == nullptr)
                continue;
            const int life = static_cast<int>(in.m_Value);
            if (in.m_From != 0)
                e->m_RemoteHitUs = in.m_AtUs;
            e->m_Pending.Add(life, in.m_From != 0 ? static_cast<int>(in.m_Before) : 0);
            if (life == 0 && e->m_DeadUs == 0) {
                e->m_DeadUs = coop::clock::NowUs();
                e->m_DeadId = 0;
                e->m_DeadSaved = in.m_From == 0;
                e->m_RemoveAtUs = 0;
            } else if (life > 0 && in.m_From != 0 && e->m_DeadUs != 0 && coop::clock::NowUs() - e->m_DeadUs > 10000000) {
                e->m_DeadUs = 0; /* leeft weer bij de partner */
            }
            if (life == 0 && (in.m_From != 0 || e->m_KillAtUs == 0)) {
                e->m_KillFrom = in.m_From;
                e->m_KillAtUs = in.m_AtUs;
            }
        }
        s_RemovalCount = 0;
        coop::game::ForEachNamedActor(coop::game::IsEnemyName, OnActor, &stage);
        for (int i = 0; i < s_RemovalCount; i++)
            coop::game::DeleteActor(s_Removals[i]);
        UpdateDying();
    }

    namespace {
        struct Nearest {
            float m_Pos[3];
            float m_BestD2 = 1.0e12f;
            coop::game::ActorInfo m_Best {};
        };

        bool OnActorNearest(const coop::game::ActorInfo& info, void* user) {
            auto& n = *static_cast<Nearest*>(user);
            int life = 0, maxLife = 0;
            std::uintptr_t lifePtr = 0;
            if (info.m_HashId == 0 || info.m_Name == nullptr)
                return false;
#ifdef COOP_TEST_NUDGE_PUZZLE
            /* Essai (NOTES 6.23) : l'objet d'enigme suivi le plus proche au lieu de l'ennemi. */
            if (Find(info.m_HashId, false) == nullptr
                || (std::strncmp(info.m_Name, "DgnObj_", 7) != 0 && std::strncmp(info.m_Name, "FldObj_", 7) != 0
                    && !coop::puzzle_names::IsExtraMovable(info.m_Name)))
                return false;
            (void)life, (void)maxLife, (void)lifePtr;
#else
            if (!coop::game::GetEnemyLife(info.m_Actor, life, maxLife, lifePtr))
                return false;
#endif
            const float dx = info.m_Pos[0] - n.m_Pos[0], dy = info.m_Pos[1] - n.m_Pos[1], dz = info.m_Pos[2] - n.m_Pos[2];
            const float d2 = dx * dx + dy * dy + dz * dz;
            if (d2 < n.m_BestD2) {
                n.m_BestD2 = d2;
                n.m_Best = info;
            }
            return false;
        }
    }

    void DebugNudgeNearest() {
        coop::game::PlayerState player;
        if (!coop::game::ReadPlayer(player))
            return;
        Nearest n;
        std::memcpy(n.m_Pos, player.m_Pos, sizeof(n.m_Pos));
        coop::game::ForEachListedActor(OnActorNearest, &n);
        if (n.m_Best.m_Actor == 0) {
            Logging.Log("[botw-coop] vijandpositie : TESTTOOL, geen actieve kaartvijand");
            return;
        }
        float mtx[12];
        coop::game::GetActorMtx(n.m_Best.m_Actor, mtx);
        const float from[3] = { mtx[3], mtx[7], mtx[11] };
#ifdef COOP_TEST_NUDGE_FAR
        /* Essai gd3 : copie envoyee hors du rayon de 150 m chez ce joueur seulement. */
        mtx[3] += 170.0f;
        mtx[7] += 30.0f;
#else
        mtx[3] += 4.0f;
        mtx[7] += 0.5f;
#endif
        int rc = coop::game::SetActorCharacterPos(n.m_Best.m_Actor, mtx, false);
        if (rc == -2)
            rc = 100 + coop::game::SetActorBodyTransform(n.m_Best.m_Actor, mtx);
        Logging.Log("[botw-coop] vijandpositie : TESTTOOL, %s %08x verplaatst van (%.2f, %.2f, %.2f) naar (%.2f, %.2f, %.2f), rc=%d",
            n.m_Best.m_Name, n.m_Best.m_HashId, static_cast<double>(from[0]), static_cast<double>(from[1]), static_cast<double>(from[2]),
            static_cast<double>(mtx[3]), static_cast<double>(mtx[7]), static_cast<double>(mtx[11]), rc);
    }

    /* Outil de test : position des ennemis de carte actifs, pour comparer les deux mondes. */
    namespace {
        bool OnActorLogPos(const coop::game::ActorInfo& info, void*) {
            if (info.m_HashId == 0 || info.m_Name == nullptr || std::strncmp(info.m_Name, "Enemy_", 6) != 0
                || coop::game::GetActorState(info.m_Actor) != 1)
                return false;
            const Entry* e = Find(info.m_HashId, false);
            Logging.Log("[botw-coop] vijandpositie : meting %s %08x op (%.2f, %.2f, %.2f)%s",
                info.m_Name, info.m_HashId, static_cast<double>(info.m_Pos[0]), static_cast<double>(info.m_Pos[1]),
                static_cast<double>(info.m_Pos[2]), e && e->m_Following ? " (we volgen de andere speler)" : "");
            return false;
        }
    }

    bool KeepOwn(const coop::game::ActorInfo& info, bool saved) {
        if (!coop::solo_rules::IsSolo(info.m_Name))
            return false;
        coop::game::PlayerState player;
        if (!coop::game::ReadPlayer(player))
            return true; /* straks nog eens gekeken */
        const Entry* e = Find(info.m_HashId, false);
        const std::uint64_t now = coop::clock::NowUs();
        const float dist = Distance(info.m_Pos, player.m_Pos);
        const bool keep = coop::solo_rules::KeepOwn(dist, e != nullptr && e->m_OurHitUs != 0 ? now - e->m_OurHitUs : coop::solo_rules::NeverHit, saved);
        static std::uint32_t s_Kept = 0;
        if (keep ? s_Kept != info.m_HashId : s_Kept == info.m_HashId) {
            s_Kept = keep ? info.m_HashId : 0;
            static coop::log_budget::Budget s_KeepLogs { 100 };
            if (s_KeepLogs.Allow())
                Logging.Log("[botw-coop] eigen vijand : %s %08x is bij de partner verslagen, de onze op %.0f m %s", info.m_Name, info.m_HashId,
                    static_cast<double>(dist), keep ? "blijft staan" : "mag nu weg");
        }
        return keep;
    }

    bool KeepForLoot(const coop::game::ActorInfo& info, std::uint64_t ageFrames) {
        if (!coop::loot_rules::BothGetLoot(info.m_Name))
            return false;
        Dying* d = DyingFor(info.m_HashId);
        if (d == nullptr || d->m_Actor != info.m_Actor || d->m_GoneUs != 0)
        {
            const Entry* e = Find(info.m_HashId, false);
            return ageFrames < LootGraceFrames && (e == nullptr || !e->m_NoLoot);
        }
        if (!d->m_HeldLogged) {
            d->m_HeldLogged = true;
            Logging.Log("[botw-coop] buit : %s %08x nog niet weggehaald, sterft eerst zelf", info.m_Name, info.m_HashId);
        }
        return true;
    }

    bool WorldStopped() {
        const auto seen = s_PulseMs.load(std::memory_order_relaxed);
        return s_WorldStopped.load(std::memory_order_relaxed) || (seen != 0 && coop::clock::NowMs() > seen + 1000);
    }

    void OnBloodMoon() {
        /* Een oude melding mag een teruggekeerde vijand niet raken. */
        for (auto& e : s_Entries) {
            e.m_Pending = {};
            e.m_KillAtUs = 0;
            e.m_NoLoot = false;
            e.m_DeadUs = 0;
            e.m_LastLife = -1;
        }
        if (s_LootedCount == 0)
            return;
        Logging.Log("[botw-coop] buit : bloedmaan, %d verslagen vijand(en) vergeten", s_LootedCount);
        s_LootedCount = 0;
    }

    PartnerView ViewPartner(std::uint32_t hashId) {
        PartnerView view;
        const Entry* e = hashId != 0 ? Find(hashId, false) : nullptr;
        if (e == nullptr)
            return view;
        view.m_AtUs = e->m_RemoteDistAtUs;
        view.m_HasPos = PositionFresh(e->m_RemoteAtUs);
        for (int k = 0; k < 3; k++)
            view.m_Pos[k] = e->m_RemoteMtx[4 * k + 3];
        if (PositionFresh(e->m_LeaseAtUs))
            view.m_Leader = e->m_LeaseOwner;
        else if (PositionFresh(e->m_RemoteDistAtUs))
            view.m_Leader = e->m_Following ? e->m_RemoteFrom : coop::session::g_LocalId.load();
        return view;
    }

    bool IsDead(std::uint32_t hashId) {
        const Entry* e = hashId != 0 ? Find(hashId, false) : nullptr;
        return e != nullptr && e->m_DeadUs != 0;
    }

    bool IsFollowingPartner(std::uint32_t hashId) {
        if (hashId == 0)
            return false;
        if (coop::rune_share::Follows(hashId))
            return true;
        const Entry* e = Find(hashId, false);
        return e != nullptr && e->m_Following;
    }

    bool IsFighting(std::uint32_t hashId) {
        const Entry* e = hashId != 0 ? Find(hashId, false) : nullptr;
        if (e != nullptr && e->m_Animal)
            return false;
        if (e != nullptr && e->m_Following && coop::aggro_rules::IsFightSequence(e->m_RemoteSeq[0]))
            return true;
        const Tracked* t = hashId != 0 ? TrackedByHash(hashId) : nullptr;
        if (t == nullptr || Gone(*t))
            return false;
        char name[SeqBox::Words * 8];
        std::uint32_t count = 0;
        const SeqBox& box = t->m_Following.load(std::memory_order_relaxed) ? t->m_Want[0] : t->m_Seq[0];
        return box.Read(name, count) && count != 0 && coop::aggro_rules::IsFightSequence(name);
    }

    bool AnyFight() {
        for (const Tracked& t : s_Tracked)
            if (const auto hash = t.m_Hash.load(std::memory_order_relaxed); hash != 0 && !Gone(t) && IsFighting(hash))
                return true;
        return false;
    }

    void NoteRuneMoved(std::uint32_t hashId) {
        RuneMoved* slot = &s_RuneMoved[0];
        for (RuneMoved& r : s_RuneMoved) {
            if (r.m_Hash == hashId) {
                slot = &r;
                break;
            }
            if (r.m_Frame < slot->m_Frame)
                slot = &r;
        }
        *slot = { hashId, s_Frames };
    }

    void Forget(std::uint32_t hashId) {
        if (hashId == 0)
            return;
        if (Entry* e = Find(hashId, false))
            *e = {};
        /* Adres van zijn animatielijst loslaten : een volgende acteur op dat adres is geen gevolgde kopie. */
        if (Tracked* t = TrackedByHash(hashId)) {
            t->m_List.store(0, std::memory_order_release);
            t->m_Following.store(false, std::memory_order_release);
            t->m_Hash.store(0, std::memory_order_relaxed);
        }
    }

    void DebugLogPositions() {
        coop::game::ForEachListedActor(OnActorLogPos, nullptr);
        Logging.Log("[botw-coop] vijandpositie : %lu verzonden, %lu correcties in totaal ; animaties : %lu gemeld, %lu opnieuw afgespeeld, %u geblokkeerd (modus %u)",
            s_PosSent, s_PosApplied, s_SeqSent, s_SeqPlayed, s_SeqBlocked.load(), coop::config::g_EnemyAnim);
    }

    bool OnSequenceStart(std::uintptr_t list, const char* name, int slot, int bank) {
        if (coop::config::g_EnemyAnim == 0 || name == nullptr)
            return true;
        Tracked* t = TrackedFor(list);
        if (t == nullptr)
            return true;
        if (list == s_ReplayList.load(std::memory_order_acquire))
            return true; /* notre propre demande de rejeu */
        const bool following = t->m_Following.load(std::memory_order_acquire);
        if (s_SeqLogs.fetch_add(1, std::memory_order_relaxed) < 80 || LogAllSeq)
            Logging.Log("[botw-coop] vijandanimatie : %08x slot %d bank %d \"%s\" (%s)", t->m_Hash.load(std::memory_order_relaxed),
                slot, bank, name, following ? "gevolgde kopie" : "is leidend");
        if (slot < 0 || slot >= SeqSlots)
            return true;
        if (!following) {
            t->m_Seq[slot].Write(name);
            return true;
        }
        if (Gone(*t))
            return true; /* niet meer gevolgd, of de lijst is nu van een andere acteur : niet weigeren */
        t->m_Want[slot].Write(name);
        if (coop::config::g_EnemyAnim == 2) {
            const auto hurt = t->m_HurtFrame.load(std::memory_order_acquire);
            if (hurt != 0 && s_FrameNow.load(std::memory_order_relaxed) - hurt < HurtPassFrames) {
                /* Notre joueur vient de la frapper : sa reaction au coup passe. */
                if (s_SeqHurtPass.fetch_add(1, std::memory_order_relaxed) < 40)
                    Logging.Log("[botw-coop] vijandanimatie : %08x \"%s\" aan onze AI overgelaten (klap bij ons ontvangen)",
                        t->m_Hash.load(std::memory_order_relaxed), name);
                /* Een ouder geweigerd verzoek is nu achterhaald : krijgen wij na deze klap de leiding, dan mag
                   ReplayBlocked het niet over de reactie op de klap heen spelen. */
                t->m_Blocked[slot].Write("");
                return true;
            }
            s_SeqBlocked.fetch_add(1, std::memory_order_relaxed);
            t->m_Blocked[slot].Write(name);
            return false;
        }
        return true;
    }

    /* Outil de test : vie de tous les ennemis de carte actifs a moins de radius m mise a 1 (le joueur les acheve
       ensuite, une bombe par exemple : mort normale, drapeaux et camp traites par le jeu). */
    namespace {
        struct Weaken {
            float m_Pos[3];
            float m_Radius;
            int m_Count;
            int m_Value;
        };
        bool OnActorWeaken(const coop::game::ActorInfo& info, void* user) {
            auto* w = static_cast<Weaken*>(user);
            if (info.m_HashId == 0 || info.m_Name == nullptr || std::strncmp(info.m_Name, "Enemy_", 6) != 0
                || coop::game::GetActorState(info.m_Actor) != 1)
                return false;
            const float dx = info.m_Pos[0] - w->m_Pos[0], dy = info.m_Pos[1] - w->m_Pos[1], dz = info.m_Pos[2] - w->m_Pos[2];
            if (dx * dx + dy * dy + dz * dz > w->m_Radius * w->m_Radius)
                return false;
            int life = 0, maxLife = 0;
            std::uintptr_t lifePtr = 0;
            if (!coop::game::GetEnemyLife(info.m_Actor, life, maxLife, lifePtr) || life <= w->m_Value)
                return false;
            std::memcpy(reinterpret_cast<void*>(lifePtr), &w->m_Value, sizeof(w->m_Value));
            w->m_Count++;
            Logging.Log("[botw-coop] vijandleven : TESTTOOL, %s %08x %d -> %d", info.m_Name, info.m_HashId, life, w->m_Value);
            return false;
        }
    }

    void DebugWeakenAll(float radius, int value) {
        coop::game::PlayerState player;
        if (!coop::game::ReadPlayer(player))
            return;
        Weaken w {};
        std::memcpy(w.m_Pos, player.m_Pos, sizeof(w.m_Pos));
        w.m_Radius = radius;
        w.m_Value = value < 0 ? 0 : value;
        coop::game::ForEachListedActor(OnActorWeaken, &w);
        Logging.Log("[botw-coop] vijandleven : TESTTOOL, %d vijand(en) binnen %.0f m op %d levenspunt(en) gezet", w.m_Count,
            static_cast<double>(radius), w.m_Value);
    }

    namespace {
        bool OnActorBoss(const coop::game::ActorInfo& info, void* user) {
            int life = 0, maxLife = 0;
            std::uintptr_t lifePtr = 0;
            return coop::solo_rules::IsSolo(info.m_Name) && coop::game::GetEnemyLife(info.m_Actor, life, maxLife, lifePtr) && life > 0
                && OnActorNearest(info, user);
        }
    }

    void DebugHurtBoss(int amount, bool last) {
        coop::game::PlayerState player;
        if (!coop::game::ReadPlayer(player))
            return;
        Nearest n;
        std::memcpy(n.m_Pos, player.m_Pos, sizeof(n.m_Pos));
        coop::game::ForEachListedActor(OnActorBoss, &n);
        int life = 0, maxLife = 0;
        std::uintptr_t lifePtr = 0;
        if (n.m_Best.m_Actor == 0 || !coop::game::GetEnemyLife(n.m_Best.m_Actor, life, maxLife, lifePtr)) {
            Logging.Log("[botw-coop] vijandleven : TESTTOOL, geen grote baas in de buurt");
            return;
        }
        const int after = std::max(last ? 0 : 1, life - amount);
        std::memcpy(reinterpret_cast<void*>(lifePtr), &after, sizeof(after));
        Logging.Log("[botw-coop] vijandleven : TESTTOOL, grote baas %s %08x %d -> %d op %.0f m", n.m_Best.m_Name, n.m_Best.m_HashId, life, after,
            static_cast<double>(std::sqrt(n.m_BestD2)));
    }

    void DebugHurtNearest(int amount) {
        coop::game::PlayerState player;
        if (!coop::game::ReadPlayer(player))
            return;
        Nearest n;
        std::memcpy(n.m_Pos, player.m_Pos, sizeof(n.m_Pos));
        coop::game::ForEachListedActor(OnActorNearest, &n);
        int life = 0, maxLife = 0;
        std::uintptr_t lifePtr = 0;
        if (n.m_Best.m_Actor == 0 || !coop::game::GetEnemyLife(n.m_Best.m_Actor, life, maxLife, lifePtr)) {
            Logging.Log("[botw-coop] vijandleven : TESTTOOL, geen actieve kaartvijand");
            return;
        }
        int after = life - amount;
        if (after < 1)
            after = 1;
        std::memcpy(reinterpret_cast<void*>(lifePtr), &after, sizeof(after));
        Logging.Log("[botw-coop] vijandleven : TESTTOOL, %s %08x %d -> %d", n.m_Best.m_Name, n.m_Best.m_HashId, life, after);
    }

}
