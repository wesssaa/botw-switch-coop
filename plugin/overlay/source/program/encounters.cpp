#include "encounters.hpp"

#include "anim_state.hpp"
#include "clock.hpp"
#include "config.hpp"
#include "cutscene.hpp"
#include "encounter_presence.hpp"
#include "flags.hpp"
#include "lib.hpp"
#include "notify.hpp"
#include "solo_rules.hpp"
#include <lib/log/logger_mgr.hpp>

#include <algorithm>
#include <atomic>
#include <bit>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <iterator>

namespace coop::encounters {
    namespace {
        template <typename T>
        class Queue {
        public:
            bool Push(const T& message) {
                const auto head = m_Head.load(std::memory_order_relaxed);
                if (head - m_Tail.load(std::memory_order_acquire) >= Capacity)
                    return false;
                m_Messages[head % Capacity] = message;
                m_Head.store(head + 1, std::memory_order_release);
                return true;
            }

            bool Pop(T& message) {
                const auto tail = m_Tail.load(std::memory_order_relaxed);
                if (tail == m_Head.load(std::memory_order_acquire))
                    return false;
                message = m_Messages[tail % Capacity];
                m_Tail.store(tail + 1, std::memory_order_release);
                return true;
            }

        private:
            static constexpr std::uint32_t Capacity = 64;
            T m_Messages[Capacity];
            std::atomic<std::uint32_t> m_Head { 0 }, m_Tail { 0 };
        };

        constexpr std::uint64_t PresenceEveryMs = 1000;
        constexpr std::uint64_t PresenceLifetimeMs = 3000;
        constexpr int LifeLimit = 100000000;

        struct Scope {
            std::uint64_t m_Stage = 0;
            std::uint64_t m_Connection = 0;
        };

        constexpr std::uint32_t BeastHash = 0x9b3e2effu;
        enum class Kind { Open, Close, Damage, Eye, Beaten };

        struct Incoming {
            Scope m_Scope;
            Kind m_Kind = Kind::Open;
            unsigned m_Hash = 0;
            unsigned m_Attempt = 0;
            int m_Value = 0;
            std::uint64_t m_ReceivedMs = 0;
        };

        struct Outgoing {
            Scope m_Scope;
            std::uint64_t m_WrittenMs = 0;
            char m_Text[64] = {};
        };

        struct Encounter {
            std::uint32_t m_Hash = 0;
            std::uintptr_t m_Actor = 0;
            unsigned m_Attempt = 0;
            int m_LastLife = -1;
            int m_MaxLife = 0;
            int m_Pending = 0;
            std::uint64_t m_PresenceMs = 0;
            bool m_Closing = false;
            bool m_IndexedBeast = false;
            bool m_Beaten = false; /* de partner versloeg hem (KILL) : hier ook dood, zodra dat rustig kan */
            std::uint32_t m_RemainingEyes = 0xffffffffu;
            coop::anim_state::BeastEyeRequests m_PendingEyes;
            /* Grote baas met een eigen exemplaar per speler (OnSoloEnemy). */
            bool m_Solo = false;
            bool m_Joined = false;      /* wij deden al mee voor m_Pool */
            int m_PendingBefore = 0;    /* schade van voor m_Pool */
            int m_Pool = 0;             /* leven bij het begin, nog toe te passen */
            std::uint32_t m_ActorId = 0;
            coop::solo_rules::Surface m_Surface;
            std::uint64_t m_SinceMs = 0; /* sinds wanneer wij ertegen vechten */
            std::uint64_t m_WaitedMs = 0, m_WaitLogMs = 0; /* verslagen, maar nog onder het zand */
        };

        Queue<Incoming> s_In;
        Queue<Outgoing> s_Out;
        std::atomic<std::uint64_t> s_Connection { 1 };
        std::atomic<bool> s_IndexedBeast { false };
        std::atomic<bool> s_KillCap { false };
        std::atomic<bool> s_SoloCap { false };
        std::uint64_t s_PassMs = 0; /* tijd sinds de vorige ronde */
        /* Exemplaren waarvoor de melding "samen" al geweest is. */
        std::uint32_t s_Told[8] = {};
        int s_ToldNext = 0;
        Scope s_Scope;
        Encounter s_Table[8];
        std::uint64_t s_Now = 0;
        float s_Player[3] = {};
        bool s_HavePlayer = false;
        bool s_Busy = false;
        /* Laatste klap op een baas in een Goddelijk Beest voor allebei : pas als het hier even rustig is, dus na het intro,
           niet tijdens een filmpje, laden of game over. De server herhaalt KILL zolang de baas hier nog leeft. */
        constexpr std::uint64_t BeatenQuietMs = 2000;
        std::uint64_t s_BusyMs = 0;
        bool s_Alive = false;
        /* Journal des dégâts envoyés, écartés ou absorbés (essai ganon10 : 30 et 100 PV d'écart entre les
           deux parties à mi-combat de Ganon, sans trace du chemin qui les a perdus). */
        std::atomic<std::uint32_t> s_DamageLogs { 0 };
        constexpr std::uint32_t DamageLogLimit = 1500;

        template <typename... Args>
        void LogDamage(const char* format, Args... args) {
            if (s_DamageLogs.fetch_add(1, std::memory_order_relaxed) < DamageLogLimit)
                Logging.Log(format, args...);
        }

        bool Current(Scope message, Scope current) {
            return message.m_Stage != 0 && message.m_Stage == current.m_Stage &&
                message.m_Connection == current.m_Connection;
        }

        Encounter* Find(std::uint32_t hash, bool create) {
            for (auto& encounter : s_Table)
                if (encounter.m_Hash == hash)
                    return &encounter;
            if (create) {
                for (auto& encounter : s_Table) {
                    if (encounter.m_Hash == 0 || s_Now - encounter.m_PresenceMs > PresenceLifetimeMs) {
                        encounter = {};
                        encounter.m_Hash = hash;
                        return &encounter;
                    }
                }
            }
            return nullptr;
        }

        template <typename... Args>
        bool Send(const char* format, Args... args) {
            Outgoing msg;
            msg.m_Scope = s_Scope;
            msg.m_WrittenMs = s_Now;
            std::snprintf(msg.m_Text, sizeof(msg.m_Text), format, args...);
            return s_Out.Push(msg);
        }

        void Leave(Encounter& encounter) {
            if (encounter.m_PresenceMs != 0 && !Send(encounter.m_Solo ? "ENS %08x 0 0" : "ENC %08x 0 0", encounter.m_Hash))
                return; /* Le prochain passage réessaie si la file se libère. */
            encounter = {};
        }

        /* Alleen onthouden ; OnSoloEnemy past het toe. */
        void HandleSolo(Encounter& e, const Incoming& msg) {
            if (msg.m_Kind == Kind::Open) {
                if (e.m_Pool == 0)
                    e.m_Joined = e.m_Attempt != 0;
                e.m_Attempt = msg.m_Attempt;
                e.m_PendingBefore = std::min(LifeLimit, e.m_PendingBefore + e.m_Pending);
                e.m_Pending = 0;
                e.m_Pool = msg.m_Value;
                Logging.Log("[botw-coop] grote baas : %08x samen, poging nr.%u, leven %d", msg.m_Hash, msg.m_Attempt, msg.m_Value);
            } else if (e.m_Attempt == 0 || e.m_Attempt != msg.m_Attempt) {
                LogDamage("[botw-coop] grote baas : %08x bericht van poging %u genegeerd (hier %u)", msg.m_Hash, msg.m_Attempt, e.m_Attempt);
            } else if (msg.m_Kind == Kind::Close) {
                e.m_Attempt = 0;
                Logging.Log("[botw-coop] grote baas : %08x weer van ons alleen, poging nr.%u", msg.m_Hash, msg.m_Attempt);
            } else if (msg.m_Kind == Kind::Damage) {
                if (msg.m_Value >= e.m_MaxLife)
                    e.m_Beaten = true;
                else
                    e.m_Pending = std::min(LifeLimit, e.m_Pending + msg.m_Value);
            }
        }

        void Handle(const Incoming& msg) {
            auto* encounter = Find(msg.m_Hash, false);
            if (encounter == nullptr || encounter->m_PresenceMs == 0 ||
                s_Now - encounter->m_PresenceMs > PresenceLifetimeMs) {
                if (msg.m_Kind == Kind::Damage)
                    LogDamage("[botw-coop] ontmoeting : %08x ontvangen schade %d HP genegeerd (lokale aanwezigheid %s)",
                        msg.m_Hash, msg.m_Value, encounter == nullptr ? "afwezig" : "verouderd");
                return;
            }
            if (encounter->m_Solo) {
                HandleSolo(*encounter, msg);
                return;
            }
            if (msg.m_Kind == Kind::Beaten) {
                if (!encounter->m_Beaten)
                    Logging.Log("[botw-coop] ontmoeting : %08x verslagen door de partner, valt hier ook zodra het rustig is", msg.m_Hash);
                encounter->m_Beaten = true;
                return;
            }
            if (msg.m_Kind == Kind::Open) {
                if (encounter->m_Attempt == msg.m_Attempt)
                    return;
                encounter->m_Attempt = msg.m_Attempt;
                encounter->m_Pending = 0;
                encounter->m_LastLife = -1;
                encounter->m_Closing = false;
                encounter->m_PendingEyes = {};
                if (msg.m_Hash == BeastHash)
                    coop::anim_state::CancelBeastEyes();
                Logging.Log("[botw-coop] ontmoeting : %08x gedeeld, poging nr.%u, leven gemeld %d",
                    msg.m_Hash, msg.m_Attempt, msg.m_Value);
                return;
            }
            if (encounter->m_Attempt != msg.m_Attempt || encounter->m_Closing) {
                if (msg.m_Kind == Kind::Damage)
                    LogDamage("[botw-coop] ontmoeting : %08x ontvangen schade %d HP genegeerd (poging %u, lokaal %u%s)",
                        msg.m_Hash, msg.m_Value, msg.m_Attempt, encounter->m_Attempt,
                        encounter->m_Closing ? ", wordt gesloten" : "");
                return;
            }
            if (msg.m_Kind == Kind::Close) {
                /* Les dégâts déjà reçus dans la tentative précèdent sa fermeture. */
                encounter->m_Closing = true;
                Logging.Log("[botw-coop] ontmoeting : %08x individueel, poging nr.%u beeindigd",
                    msg.m_Hash, msg.m_Attempt);
            } else if (msg.m_Kind == Kind::Eye) {
                const auto bit = 1u << msg.m_Value;
                auto& eyes = encounter->m_PendingEyes;
                if (encounter->m_IndexedBeast && !(eyes.m_Mask & bit)) {
                    eyes.m_Mask |= bit;
                    eyes.m_Received[msg.m_Value] = msg.m_ReceivedMs;
                    Logging.Log("[botw-coop] ontmoeting : extern oog %02d ontvangen, poging nr.%u",
                        msg.m_Value, msg.m_Attempt);
                }
            } else if (!encounter->m_IndexedBeast) {
                encounter->m_Pending = std::min(LifeLimit, encounter->m_Pending + msg.m_Value);
            }
        }

        void UpdateBeast(Encounter& encounter, int life, int maximum) {
            coop::anim_state::BeastEyeMasks masks;
            if (maximum != 8 || !coop::anim_state::ReadBeastWeakPoints(encounter.m_Actor, masks)
                || masks.m_AfterDamageB == 0xffffffffu) {
                coop::anim_state::CancelBeastEyes();
                return;
            }

            const auto remaining = masks.m_AfterDamageB;
            if (encounter.m_PresenceMs != 0 && s_Now - encounter.m_PresenceMs > PresenceLifetimeMs) {
                encounter.m_Attempt = 0;
                encounter.m_PendingEyes = {};
                encounter.m_Closing = false;
                coop::anim_state::CancelBeastEyes();
            }
            if (!encounter.m_Closing && encounter.m_Attempt != 0 && encounter.m_RemainingEyes != 0xffffffffu) {
                auto hits = encounter.m_RemainingEyes & ~remaining & ~masks.m_Replayed & coop::anim_state::SharedBeastEyes;
                while (hits != 0) {
                    const auto eye = std::countr_zero(hits);
                    const auto bit = 1u << eye;
                    if (!Send("ENEYE %08x %u %d", BeastHash, encounter.m_Attempt, eye))
                        return;
                    encounter.m_RemainingEyes &= ~bit;
                    hits &= ~bit;
                    Logging.Log("[botw-coop] ontmoeting : lokaal oog %02d weggehaald (masker %08x, poging nr.%u)",
                        eye, remaining, encounter.m_Attempt);
                }
            }
            encounter.m_RemainingEyes = remaining;
            encounter.m_LastLife = life;

            if ((!s_Busy || encounter.m_PresenceMs != 0) &&
                (encounter.m_PresenceMs == 0 || s_Now - encounter.m_PresenceMs >= PresenceEveryMs) &&
                Send("ENB %08x %d %d %x", BeastHash, life, maximum, remaining))
                encounter.m_PresenceMs = s_Now;

            encounter.m_PendingEyes.m_Mask &= remaining;
            if (encounter.m_Closing || encounter.m_Attempt == 0 || life <= 1 || s_Busy) {
                coop::anim_state::CancelBeastEyes();
                if (encounter.m_Closing) {
                    encounter.m_Attempt = 0;
                    encounter.m_PendingEyes = {};
                    encounter.m_Closing = false;
                }
                return;
            }
            coop::anim_state::RequestBeastEyes(encounter.m_Actor, s_Scope.m_Stage, encounter.m_PendingEyes);
        }
    }

    void BeginPass(std::uint64_t stageRevision) {
        const Scope scope {stageRevision, s_Connection.load(std::memory_order_acquire)};
        if (!Current(s_Scope, scope)) {
            coop::anim_state::CancelBeastEyes();
            for (auto& encounter : s_Table)
                encounter = {};
            s_Scope = scope;
        }

        const auto last = s_Now;
        s_Now = coop::clock::NowMs();
        s_PassMs = last != 0 ? s_Now - last : 0;
        Incoming msg;
        for (int n = 0; n < 32 && s_In.Pop(msg); n++)
            if (Current(msg.m_Scope, scope))
                Handle(msg);

        coop::game::PlayerState player;
        s_HavePlayer = stageRevision != 0 && coop::game::ReadPlayer(player);
        s_Busy = s_HavePlayer && coop::cutscene::IsEventActive();
        int life = 0, maxLife = 0;
        std::uintptr_t lifePtr = 0;
        s_Alive = s_HavePlayer && coop::game::GetPlayerLife(life, maxLife, lifePtr) && life > 0;
        if (s_Busy || !s_Alive)
            s_BusyMs = s_Now;
        if (s_HavePlayer)
            std::memcpy(s_Player, player.m_Pos, sizeof(s_Player));
    }

    void OnQuestEnemy(const coop::game::ActorInfo& info) {
        if (!s_HavePlayer || s_Scope.m_Connection != s_Connection.load(std::memory_order_acquire))
            return;

        const float dx = info.m_Pos[0] - s_Player[0], dy = info.m_Pos[1] - s_Player[1], dz = info.m_Pos[2] - s_Player[2];
        const Encounter* known = Find(info.m_HashId, false);
        const bool member = known != nullptr && known->m_PresenceMs != 0 &&
            s_Now - known->m_PresenceMs <= PresenceLifetimeMs;
        const bool near = InRange(dx * dx + dy * dy + dz * dz, member);
        int life = 0, maxLife = 0;
        std::uintptr_t lifePtr = 0;
        const bool sampled = near && coop::game::GetEnemyLife(info.m_Actor, life, maxLife, lifePtr)
            && life >= 0 && life <= maxLife && maxLife > 0 && maxLife < LifeLimit;
        const bool present = sampled && life > 0;
        Encounter* encounter = Find(info.m_HashId, present && !s_Busy);
        if (encounter == nullptr)
            return;
        if (info.m_HashId == BeastHash && encounter->m_PresenceMs == 0)
            encounter->m_IndexedBeast = s_IndexedBeast.load(std::memory_order_acquire);
        const bool indexedBeast = encounter->m_IndexedBeast;
        if (!present) {
            if (indexedBeast) {
                coop::anim_state::CancelBeastEyes();
                Leave(*encounter);
                return;
            }
            /* Le coup fatal lance la cinematique de mort dans le meme passage (essai ganon15 : 50 PV -> 0 chez J1,
               Demo145 aussitot) : exiger « pas d'evenement » perdait ces derniers PV, et Ganon restait a 50 PV
               au lieu de 1 chez J2. Comme pour le seuil de mi-vie, la baisse finale est partagee meme pendant
               un evenement. */
            if (sampled && encounter->m_Actor == info.m_Actor && encounter->m_MaxLife == maxLife
                && encounter->m_Attempt != 0 && !encounter->m_Closing && encounter->m_LastLife > 0) {
                if (!Send("ENCD %08x %u %d", info.m_HashId, encounter->m_Attempt, encounter->m_LastLife))
                    return;
                encounter->m_LastLife = 0;
            }
            /* Een keer : Leave maakt hem daarna leeg. */
            if (sampled && encounter->m_Actor == info.m_Actor && encounter->m_PresenceMs != 0 && s_KillCap.load(std::memory_order_acquire)
                && coop::flags::IsBeastBoss(info.m_HashId)) {
                if (!Send("KILL %08x", info.m_HashId))
                    return;
                Logging.Log("[botw-coop] ontmoeting : %s %08x hier verslagen, gemeld", info.m_Name, info.m_HashId);
            }
            Leave(*encounter);
            return;
        }
        if (encounter->m_Actor != 0 && (encounter->m_Actor != info.m_Actor || encounter->m_MaxLife != maxLife ||
                                      (encounter->m_Attempt != 0 && life > encounter->m_LastLife && encounter->m_LastLife >= 0))) {
            /* Un acteur remplacé ou une vie restaurée ouvre sa propre tentative. */
            if (indexedBeast)
                coop::anim_state::CancelBeastEyes();
            Leave(*encounter);
            return;
        }

        encounter->m_Actor = info.m_Actor;
        encounter->m_MaxLife = maxLife;
        if (indexedBeast) {
            UpdateBeast(*encounter, life, maxLife);
            return;
        }
        if (s_Busy) {
            /* Conseil ou dialogue pendant le combat : un participant garde sa presence (essai ganon09 :
               les conseils de fin d'introduction fermaient la tentative 3 s apres son ouverture). Un joueur
               qui n'est pas encore entre ne rejoint pas pendant un evenement. */
            if (member && s_Now - encounter->m_PresenceMs >= PresenceEveryMs &&
                Send("ENC %08x %d %d", info.m_HashId, life, maxLife))
                encounter->m_PresenceMs = s_Now;
            /* Le coup qui fait passer un boss sous un seuil lance aussitot sa transition (Ganon a 4 000 PV :
               Demo717_0) : la baisse arrive dans le meme passage que l'evenement. Essai ganon11 : 132 PV de J1
               (4040 -> 3908) restaient chez lui seul. Une baisse pendant un evenement est donc partagee comme
               un coup local ; les degats recus, eux, attendent la fin de l'evenement. */
            if (encounter->m_Attempt != 0 && !encounter->m_Closing && encounter->m_LastLife > life) {
                if (!Send("ENCD %08x %u %d", info.m_HashId, encounter->m_Attempt, encounter->m_LastLife - life))
                    return;
                LogDamage("[botw-coop] ontmoeting : %s %08x daling van %d HP tijdens een gebeurtenis (%d -> %d), poging nr.%u, verzonden",
                    info.m_Name, info.m_HashId, encounter->m_LastLife - life, encounter->m_LastLife, life, encounter->m_Attempt);
            }
            encounter->m_LastLife = life;
            return;
        }
        if (encounter->m_PresenceMs == 0 || s_Now - encounter->m_PresenceMs >= PresenceEveryMs) {
            if (s_Now - encounter->m_PresenceMs > PresenceLifetimeMs) {
                encounter->m_Attempt = 0;
                encounter->m_Pending = 0;
                encounter->m_LastLife = -1;
                encounter->m_Closing = false;
            }
            if (Send("ENC %08x %d %d", info.m_HashId, life, maxLife))
                encounter->m_PresenceMs = s_Now;
        }
        if (encounter->m_Beaten && s_Alive && s_Now - s_BusyMs >= BeatenQuietMs) {
            /* Leven 0 : dit spel speelt zelf zijn dood af en geeft zijn eigen hartcontainer, hoofdterminal en kracht. */
            constexpr int target = 0;
            std::memcpy(reinterpret_cast<void*>(lifePtr), &target, sizeof(target));
            Logging.Log("[botw-coop] ontmoeting : %s %08x leven %d -> 0 (laatste klap van de partner telt voor allebei)",
                info.m_Name, info.m_HashId, life);
            encounter->m_Beaten = false;
            encounter->m_Pending = 0;
            encounter->m_LastLife = 0;
            return;
        }
        if (encounter->m_Attempt == 0)
            return;
        /* Kohga staat er alleen bij wie zelf tot hier kwam ; de server opent het gevecht pas met twee van zulke spelers. */
        if (std::strcmp(info.m_Name, "Enemy_Assassin_Senior") == 0
            && std::find(std::begin(s_Told), std::end(s_Told), info.m_HashId) == std::end(s_Told)) {
            s_Told[s_ToldNext++ % 8] = info.m_HashId;
            coop::notify::Post(coop::solo_rules::TogetherText(info.m_Name, coop::config::g_English));
        }

        if (!encounter->m_Closing && encounter->m_LastLife > life) {
            if (!Send("ENCD %08x %u %d", info.m_HashId, encounter->m_Attempt, encounter->m_LastLife - life))
                return;
            LogDamage("[botw-coop] ontmoeting : %s %08x lokale klap %d HP (%d -> %d), poging nr.%u, verzonden",
                info.m_Name, info.m_HashId, encounter->m_LastLife - life, encounter->m_LastLife, life, encounter->m_Attempt);
        }
        if (encounter->m_Pending > 0 && life > 1) {
            /* Le dernier coup et sa transition restent au jeu local. */
            const int target = std::max(1, life - encounter->m_Pending);
            std::memcpy(reinterpret_cast<void*>(lifePtr), &target, sizeof(target));
            Logging.Log("[botw-coop] ontmoeting : %s %08x leven %d -> %d (schade van de partner)",
                info.m_Name, info.m_HashId, life, target);
            life = target;
        }
        encounter->m_Pending = 0;
        encounter->m_LastLife = life;
        if (encounter->m_Closing) {
            encounter->m_Attempt = 0;
            encounter->m_Closing = false;
        }
    }

    int OnSoloEnemy(const coop::game::ActorInfo& info, std::uint32_t actorId, int life, int maxLife, std::uintptr_t lifePtr,
        std::uint64_t sinceHitUs, bool& killed) {
        namespace solo = coop::solo_rules;
        killed = false;
        if (!s_HavePlayer || !s_SoloCap.load(std::memory_order_acquire) || maxLife <= 1 || maxLife >= LifeLimit
            || s_Scope.m_Connection != s_Connection.load(std::memory_order_acquire))
            return life;

        const float dx = info.m_Pos[0] - s_Player[0], dy = info.m_Pos[1] - s_Player[1], dz = info.m_Pos[2] - s_Player[2];
        Encounter* e = Find(info.m_HashId, false);
        if (e != nullptr && e->m_Solo && (e->m_ActorId != actorId || e->m_MaxLife != maxLife
                || solo::Restarted(life, e->m_LastLife, e->m_Beaten)
                || (!e->m_Beaten && e->m_PresenceMs != 0 && s_Now - e->m_PresenceMs > PresenceLifetimeMs))) {
            /* Nieuw exemplaar (herladen, bloedmaan), leven dat het spel zelf teruggaf (Stalnox), of een tijd niet gezien :
               opnieuw beginnen. */
            Leave(*e);
            return life;
        }
        const bool member = e != nullptr && e->m_Solo && e->m_PresenceMs != 0;
        if (!s_Alive || !solo::Fights(std::sqrt(dx * dx + dy * dy + dz * dz), sinceHitUs, member, member && e->m_Beaten) || (life <= 0 && !member)) {
            if (member)
                Leave(*e);
            return life;
        }
        if (life <= 0) {
            /* Onze klap was de laatste : schade zo groot als zijn hele leven, zodat hij bij iedereen valt. */
            if (e->m_Attempt != 0 && !e->m_Beaten) {
                if (!Send("ENSD %08x %u %d", info.m_HashId, e->m_Attempt, maxLife))
                    return life;
                Logging.Log("[botw-coop] grote baas : %s %08x door ons verslagen, gemeld aan wie meevecht", info.m_Name, info.m_HashId);
            }
            Leave(*e);
            return life;
        }
        if (e == nullptr) {
            e = Find(info.m_HashId, true);
            if (e == nullptr)
                return life; /* tabel vol */
            e->m_Solo = true;
            e->m_ActorId = actorId;
            e->m_MaxLife = maxLife;
            e->m_LastLife = life;
            e->m_SinceMs = s_Now;
        }
        if (!e->m_Solo)
            return life;
        const bool risen = solo::Risen(info.m_Name, s_Now - e->m_SinceMs);
        const bool out = !solo::Burrows(info.m_Name) || e->m_Surface.Out(info.m_Pos[1], static_cast<float>(s_PassMs) / 1000.0f);

        /* Onze eigen schade, behalve als wij er net bij komen : dan zit zij in het verschil met m_Pool. */
        const bool joining = e->m_Pool > 0 && !e->m_Joined;
        const bool hit = life < e->m_LastLife;
        if (hit && !e->m_Beaten && e->m_Attempt != 0 && !joining) {
            if (!Send("ENSD %08x %u %d", info.m_HashId, e->m_Attempt, e->m_LastLife - life))
                return life;
            LogDamage("[botw-coop] grote baas : %s %08x onze klap %d (%d -> %d), poging nr.%u", info.m_Name, info.m_HashId,
                e->m_LastLife - life, e->m_LastLife, life, e->m_Attempt);
        }
        e->m_LastLife = life;

        if (!s_Busy) {
            const auto shared = solo::Share(life, e->m_PendingBefore, e->m_Pool, e->m_Pending, e->m_Joined);
            if (shared.m_Report > 0 && e->m_Attempt != 0
                && !Send("ENSD %08x %u %d", info.m_HashId, e->m_Attempt, shared.m_Report))
                return life;
            if (joining && std::find(std::begin(s_Told), std::end(s_Told), actorId) == std::end(s_Told)) {
                s_Told[s_ToldNext++ % 8] = actorId;
                coop::notify::Post(solo::TogetherText(info.m_Name, coop::config::g_English));
            }
            const bool together = solo::DiesTogether(info.m_Name);
            if (shared.m_Life <= 0 && together && !e->m_Beaten) {
                /* Alle klappen samen waren genoeg, ook al gaf niemand in zijn eigen spel de laatste : iedereen laten weten. */
                if (e->m_Attempt != 0)
                    Send("ENSD %08x %u %d", info.m_HashId, e->m_Attempt, maxLife);
                e->m_Beaten = true;
            }
            e->m_PendingBefore = e->m_Pool = e->m_Pending = 0;
            /* Leven 0 : dit spel speelt zelf zijn dood af en geeft zijn eigen buit. */
            if (e->m_Beaten && together && !out) {
                e->m_WaitedMs += std::min<std::uint64_t>(s_PassMs, 500);
                if (e->m_WaitLogMs == 0 || s_Now - e->m_WaitLogMs >= 3000) {
                    e->m_WaitLogMs = s_Now;
                    LogDamage("[botw-coop] grote baas : %s %08x wacht onder het zand, %.1f s, hoogte %.1f, laagste %.1f, Link %.1f, leven %d", info.m_Name,
                        info.m_HashId, static_cast<double>(e->m_WaitedMs) / 1000.0, static_cast<double>(info.m_Pos[1]),
                        static_cast<double>(e->m_Surface.m_Low), static_cast<double>(s_Player[1]), life);
                }
            }
            killed = e->m_Beaten && together && risen && solo::MayFall(out, e->m_WaitedMs);
            if (killed && !out)
                LogDamage("[botw-coop] grote baas : %s %08x komt niet boven, valt nu vanaf hoogte %.1f", info.m_Name, info.m_HashId,
                    static_cast<double>(info.m_Pos[1]));
            const int target = killed ? 0 : e->m_Beaten ? 1 : std::max(1, shared.m_Life);
            if (target < life) {
                std::memcpy(reinterpret_cast<void*>(lifePtr), &target, sizeof(target));
                LogDamage("[botw-coop] grote baas : %s %08x leven %d -> %d (%s)", info.m_Name, info.m_HashId, life, target,
                    killed ? "verslagen door wie meevecht, valt hier ook" : e->m_Beaten
                        ? !together ? "laatste klap is voor ons" : risen ? "verslagen door wie meevecht, wacht tot hij boven het zand is"
                            : "verslagen door wie meevecht, wacht tot hij staat"
                        : "samen");
                life = e->m_LastLife = target;
            }
            if (killed) {
                Leave(*e);
                return life;
            }
        }
        if (e->m_Beaten) {
            e->m_PresenceMs = s_Now; /* niets meer melden, wel onthouden */
            return life;
        }
        if (e->m_PresenceMs == 0 || s_Now - e->m_PresenceMs >= PresenceEveryMs || (hit && e->m_Attempt == 0))
            if (Send("ENS %08x %d %d", info.m_HashId, life, maxLife))
                e->m_PresenceMs = s_Now;
        return life;
    }

    bool OnLine(const char* line) {
        Incoming msg;
        char scene[64] = {};
        int from = 0;
        if (std::strncmp(line, "ENCON ", 6) == 0) {
            if (std::sscanf(line, "ENCON 0 %x %u %d %63s", &msg.m_Hash, &msg.m_Attempt, &msg.m_Value, scene) != 4 ||
                msg.m_Value <= 0 || msg.m_Value >= LifeLimit)
                return true;
        } else if (std::strncmp(line, "ENCOFF ", 7) == 0) {
            msg.m_Kind = Kind::Close;
            if (std::sscanf(line, "ENCOFF 0 %x %u %63s", &msg.m_Hash, &msg.m_Attempt, scene) != 3)
                return true;
        } else if (std::strncmp(line, "ENEYE ", 6) == 0) {
            msg.m_Kind = Kind::Eye;
            if (std::sscanf(line, "ENEYE %d %x %u %d %63s", &from, &msg.m_Hash, &msg.m_Attempt, &msg.m_Value, scene) != 5 ||
                from <= 0 || msg.m_Hash != BeastHash || msg.m_Value < 0 ||
                msg.m_Value >= static_cast<int>(coop::anim_state::SharedBeastEyeCount))
                return true;
            msg.m_ReceivedMs = coop::clock::NowMs();
        } else if (std::strncmp(line, "KILL ", 5) == 0) {
            msg.m_Kind = Kind::Beaten;
            msg.m_Attempt = 1; /* hoort niet bij een poging */
            if (std::sscanf(line, "KILL %d %x %63s", &from, &msg.m_Hash, scene) != 3 || from <= 0 || !coop::flags::IsBeastBoss(msg.m_Hash))
                return true;
        } else if (std::strcmp(line, "CAP KILL 1") == 0) {
            s_KillCap.store(true, std::memory_order_release);
            Logging.Log("[botw-coop] net: de laatste klap op een baas in een Goddelijk Beest telt voor allebei");
            return true;
        } else if (std::strcmp(line, "CAP SOLO 1") == 0) {
            s_SoloCap.store(true, std::memory_order_release);
            Logging.Log("[botw-coop] net: wie samen tegen een grote baas vecht, deelt zijn leven");
            return true;
        } else if (std::strncmp(line, "ENCD ", 5) == 0) {
            msg.m_Kind = Kind::Damage;
            if (std::sscanf(line, "ENCD %d %x %u %d %63s", &from, &msg.m_Hash, &msg.m_Attempt, &msg.m_Value, scene) != 5 ||
                from <= 0 || msg.m_Value <= 0 || msg.m_Value >= LifeLimit)
                return true;
        } else {
            return false;
        }
        const auto stage = coop::game::ReadLoadedStage();
        msg.m_Scope = {stage.m_Revision, s_Connection.load(std::memory_order_relaxed)};
        if (msg.m_Hash != 0 && msg.m_Attempt != 0 && stage.m_Revision != 0 && std::strcmp(scene, stage.m_Key) == 0)
            s_In.Push(msg);
        return true;
    }

    void EnableIndexedBeast() {
        s_IndexedBeast.store(true, std::memory_order_release);
    }

    void OnDisconnect() {
        s_IndexedBeast.store(false, std::memory_order_release);
        s_KillCap.store(false, std::memory_order_release);
        s_SoloCap.store(false, std::memory_order_release);
        coop::anim_state::CancelBeastEyes();
        s_Connection.fetch_add(1, std::memory_order_release);
    }

    bool PopOutgoing(const coop::game::LoadedStage& stage, char* out, std::size_t cap) {
        const Scope scope {stage.m_Revision, s_Connection.load(std::memory_order_relaxed)};
        const auto now = coop::clock::NowMs();
        Outgoing msg;
        while (s_Out.Pop(msg)) {
            if (!Current(msg.m_Scope, scope) || now - msg.m_WrittenMs >= PresenceLifetimeMs) {
                if (std::strncmp(msg.m_Text, "ENCD ", 5) == 0)
                    LogDamage("[botw-coop] ontmoeting : \"%s\" niet verzonden (%s)", msg.m_Text,
                        Current(msg.m_Scope, scope) ? "te oud" : "kaart of verbinding veranderd");
                continue;
            }
            const int size = std::snprintf(out, cap, "%s %s\n", msg.m_Text, stage.m_Key);
            return size > 0 && static_cast<std::size_t>(size) < cap;
        }
        return false;
    }
}
