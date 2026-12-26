#include "enemy_presence.hpp"

#include "clock.hpp"
#include "config.hpp"
#include "enemy_life.hpp"
#include "night_enemies.hpp"
#include "presence_rules.hpp"
#include "players.hpp"
#include "player_rows.hpp"
#include "session.hpp"
#include "solo_rules.hpp"

#include "lib.hpp"
#include <lib/log/logger_mgr.hpp>

#include <cmath>
#include <cstring>

/* Zie enemy_presence.hpp. */
namespace coop::enemy_presence {

    namespace {
        namespace rules = coop::presence_rules;

        constexpr int           ScanEvery = 6;
        constexpr std::uint64_t AsleepUs = 1000000;     /* zo lang niet wakker gezien = hier niet */
        constexpr std::uint64_t HeardUs = 5000000;      /* zo lang geldt een EHAS (elke 2 s herhaald) */
        constexpr std::uint64_t VanishUs = 500000;      /* kopie zo lang niet in de lijst = weg */
        constexpr std::uint64_t FreshCopyUs = 1500000;  /* een verse kopie staat er soms nog niet in */
        constexpr std::uint64_t AgainUs = 10000000;     /* daarna pas een nieuwe kopie */
        constexpr std::uint64_t OverviewUs = 30000000;
        constexpr std::uint64_t ForgetUs = 60000000;

        /* Een kaartvijand die hier of bij de partner gezien is. */
        struct Seen {
            std::uint32_t m_Hash = 0;
            char          m_Name[48] = {};
            int           m_Life = 0, m_MaxLife = 0;
            float         m_Pos[3] = {};
            std::uint64_t m_ListedUs = 0;     /* laatst in onze lijst, in welke staat ook */
            int           m_State = -1;
            std::uint64_t m_ActiveUs = 0;     /* laatst hier wakker en levend, binnen ReportRadius */
            std::uint64_t m_HereSinceUs = 0;  /* 0 = hier nu niet */
            std::uint64_t m_ThereSinceUs = 0; /* 0 = bij de partner nu niet */
            std::uint64_t m_MissingUs = 0;    /* sinds wanneer hij wel bij de partner is en niet hier */
            std::uint64_t m_SentUs = 0;
            std::uint64_t m_HeardUs = 0;      /* laatste EHAS */
            char          m_TheirName[48] = {};
            int           m_TheirLife = 0, m_TheirMax = 0;
            float         m_TheirPos[3] = {};
            std::uint64_t m_NotBeforeUs = 0;
            int           m_Vanished = 0;
            bool          m_Both = false;     /* ooit bij allebei gezien */
        };
        Seen s_Seen[128];

        enum class Role : std::uint8_t { Free, Creating, Copy, Leaving, Dead /* plek niet meer te gebruiken, zie night_enemies.cpp */ };
        struct Copy {
            Role           m_Role = Role::Free;
            std::uint32_t  m_Hash = 0;
            std::uintptr_t m_Actor = 0;
            std::uint32_t  m_Id = 0;
            coop::game::ActorHandle m_Handle; /* statisch : het spel onthoudt dit adres */
            char           m_Name[48] = {};
            bool           m_LifeSet = false;
            int            m_LastLife = -1;
            float          m_Pos[3] = {};
            std::uint64_t  m_SinceUs = 0, m_SeenUs = 0, m_RetryUs = 0;
        };
        Copy s_Copies[rules::MaxCopies + 12]; /* hoogstens MaxCopies tegelijk ; een mislukte houdt zijn plek voorgoed (Dead) */

        std::uint64_t s_Frames = 0, s_NowUs = 0, s_StageRevision = 0, s_LoadedUs = 0, s_OverviewUs = 0;
        coop::session::SpatialScope s_Scope;
        float s_PlayerPos[3] = {};
        float s_PartnerPos[3] = {};
        bool  s_PartnerNear = false; /* verse plek van de partner in onze scene */
        bool  s_MainField = false;
        coop::game::LoadedStage s_Stage;
        int   s_Logs = 0;
        constexpr int MaxLogs = 1500;

        float Distance(const float a[3], const float b[3]) {
            const float dx = a[0] - b[0], dy = a[1] - b[1], dz = a[2] - b[2];
            return std::sqrt(dx * dx + dy * dy + dz * dz);
        }

        double Seconds(std::uint64_t us) { return static_cast<double>(us) / 1e6; }

        Seen* Find(std::uint32_t hash, bool create) {
            Seen* free = nullptr;
            for (Seen& s : s_Seen) {
                if (s.m_Hash == hash)
                    return &s;
                if (free == nullptr && s.m_Hash == 0)
                    free = &s;
            }
            if (!create || free == nullptr)
                return nullptr;
            *free = Seen {};
            free->m_Hash = hash;
            return free;
        }

        Copy* CopyOf(std::uint32_t hash) {
            for (Copy& c : s_Copies)
                if (hash != 0 && c.m_Hash == hash && (c.m_Role == Role::Creating || c.m_Role == Role::Copy))
                    return &c;
            return nullptr;
        }

        const char* NameOf(const Seen& s) { return s.m_Name[0] != '\0' ? s.m_Name : s.m_TheirName[0] != '\0' ? s.m_TheirName : "?"; }

        void LogSeen(const Seen& s, const char* what) {
            if (s_Logs++ >= MaxLogs)
                return;
            const auto view = coop::enemy_life::ViewPartner(s.m_Hash);
            const float* pos = s.m_HereSinceUs != 0 || s.m_HeardUs == 0 ? s.m_Pos : s.m_TheirPos;
            Logging.Log("[botw-coop] vijandlijst : %s %08x %s | hier %s, partner %s, leider J%d, wij op %.0f m, partner op %.0f m", NameOf(s),
                s.m_Hash, what, s.m_HereSinceUs != 0 ? "ja" : CopyOf(s.m_Hash) != nullptr ? "kopie" : "nee", s.m_ThereSinceUs != 0 ? "ja" : "nee",
                view.m_Leader, static_cast<double>(Distance(pos, s_PlayerPos)),
                s_PartnerNear ? static_cast<double>(Distance(pos, s_PartnerPos)) : -1.0);
        }

        /* ---- Lijst van het spel ---- */

        bool SameActor(const Copy& c, std::uintptr_t actor) {
            const std::uint32_t id = coop::game::GetActorId(actor);
            return c.m_Actor == actor && (c.m_Id != 0 && id != 0 ? id == c.m_Id : std::strcmp(coop::game::GetActorName(actor), c.m_Name) == 0);
        }

        void ReadCopy(Copy& c) {
            int life = 0, maxLife = 0;
            std::uintptr_t lifePtr = 0;
            if (!coop::game::GetEnemyLife(c.m_Actor, life, maxLife, lifePtr))
                return;
            if (!c.m_LifeSet) {
                /* Eerst het leven van de partner : anders ziet enemy_life straks een klap van ons. */
                const Seen* s = Find(c.m_Hash, false);
                if (s != nullptr && s->m_TheirLife > 0 && s->m_TheirLife < life && coop::game::SetActorLifeValue(c.m_Actor, s->m_TheirLife))
                    life = s->m_TheirLife;
                c.m_LifeSet = true;
            }
            c.m_LastLife = life < 0 ? 0 : life;
        }

        /* Soorten zonder kaartnummer die niemand deelt : een keer per naam in het logboek. */
        void NoteUnshared(const coop::game::ActorInfo& info) {
            static char s_Names[24][48];
            static int s_Count = 0;
            if (coop::game::GetActorState(info.m_Actor) != 1)
                return;
            if (coop::game::ActorInfo numbered = info; coop::night_enemies::Number(numbered))
                return;
            for (int i = 0; i < s_Count; i++)
                if (std::strncmp(s_Names[i], info.m_Name, sizeof(s_Names[i]) - 1) == 0)
                    return;
            if (s_Count >= 24)
                return;
            std::strncpy(s_Names[s_Count++], info.m_Name, sizeof(s_Names[0]) - 1);
            Logging.Log("[botw-coop] vijandlijst : %s zonder kaartnummer hier gezien op %.0f m, de partner heeft deze niet vanzelf", info.m_Name,
                static_cast<double>(Distance(info.m_Pos, s_PlayerPos)));
        }

        bool OnActor(const coop::game::ActorInfo& info, void*) {
            if (info.m_Name == nullptr)
                return false;
            for (Copy& c : s_Copies) {
                if ((c.m_Role != Role::Copy && c.m_Role != Role::Leaving) || c.m_Actor != info.m_Actor)
                    continue;
                if (c.m_Id == 0)
                    c.m_Id = coop::game::GetActorId(info.m_Actor);
                if (!SameActor(c, info.m_Actor))
                    continue;
                if (coop::game::GetActorState(info.m_Actor) != 3) {
                    c.m_SeenUs = s_NowUs;
                    std::memcpy(c.m_Pos, info.m_Pos, sizeof(c.m_Pos));
                    if (c.m_Role == Role::Copy) {
                        ReadCopy(c);
                    } else if (s_NowUs >= c.m_RetryUs) {
                        c.m_RetryUs = s_NowUs + rules::AnnounceUs;
                        coop::game::DeleteActor(c.m_Actor);
                    }
                }
                return false;
            }
            if (std::strncmp(info.m_Name, "Enemy_", 6) != 0)
                return false;
            if (info.m_HashId == 0) {
                NoteUnshared(info);
                return false;
            }
            if (coop::flags::IsQuestLocalEnemy(info.m_HashId, s_Stage.m_Key) || coop::solo_rules::IsSolo(info.m_Name)
                || rules::IsDragon(info.m_Name))
                return false;
            const float dist = Distance(info.m_Pos, s_PlayerPos);
            Seen* s = Find(info.m_HashId, dist <= rules::ReportRadius);
            if (s == nullptr)
                return false;
            std::strncpy(s->m_Name, info.m_Name, sizeof(s->m_Name) - 1);
            s->m_ListedUs = s_NowUs;
            s->m_State = coop::game::GetActorState(info.m_Actor);
            std::memcpy(s->m_Pos, info.m_Pos, sizeof(s->m_Pos));
            int life = 0, maxLife = 0;
            std::uintptr_t lifePtr = 0;
            if (dist > rules::ReportRadius || !coop::game::GetEnemyLife(info.m_Actor, life, maxLife, lifePtr) || life <= 0)
                return false;
            s->m_Life = life;
            s->m_MaxLife = maxLife;
            s->m_ActiveUs = s_NowUs;
            return false;
        }

        /* ---- Kopieen ---- */

        void LogCopy(const Copy& c, const char* what) {
            if (s_Logs++ < MaxLogs)
                Logging.Log("[botw-coop] vijandkopie : %s %08x %s op (%.1f, %.1f, %.1f), %.0f m van ons", c.m_Name, c.m_Hash, what,
                    static_cast<double>(c.m_Pos[0]), static_cast<double>(c.m_Pos[1]), static_cast<double>(c.m_Pos[2]),
                    static_cast<double>(Distance(c.m_Pos, s_PlayerPos)));
        }

        /* De plek komt pas vrij als de kopie echt uit de lijst is. */
        void Remove(Copy& c, const char* why) {
            LogCopy(c, why);
            if (c.m_Role == Role::Creating) {
                coop::game::CancelActorRequest(c.m_Handle);
                c = Copy {};
                return;
            }
            if (!coop::game::IsActorListed(c.m_Actor) || !SameActor(c, c.m_Actor)) {
                c = Copy {};
                return;
            }
            c.m_Role = Role::Leaving;
            c.m_RetryUs = s_NowUs + rules::AnnounceUs;
            if (coop::game::GetActorState(c.m_Actor) != 3)
                coop::game::DeleteActor(c.m_Actor);
        }

        void Create(Seen& s, const float pos[3]) {
            Copy* c = nullptr;
            int used = 0;
            for (Copy& free : s_Copies) {
                used += free.m_Role != Role::Free && free.m_Role != Role::Dead;
                if (c == nullptr && free.m_Role == Role::Free)
                    c = &free;
            }
            if (c == nullptr || used >= rules::MaxCopies)
                return; /* later opnieuw */
            c->m_Hash = s.m_Hash;
            std::memcpy(c->m_Name, s.m_TheirName, sizeof(c->m_Name));
            std::memcpy(c->m_Pos, pos, sizeof(c->m_Pos));
            c->m_SinceUs = s_NowUs;
            if (!coop::game::RequestCreateActor(c->m_Name, pos, c->m_Handle)) {
                LogCopy(*c, "GEWEIGERD door het spel");
                s.m_Vanished = rules::MaxVanished;
                if (c->m_Handle.m_Unit != 0)
                    c->m_Role = Role::Dead;
                else
                    *c = Copy {};
                return;
            }
            c->m_Role = Role::Creating;
            LogCopy(*c, "aangevraagd : de partner heeft hem en wij niet");
        }

        void UpdateCopies() {
            for (Copy& c : s_Copies) {
                if (c.m_Role == Role::Free || c.m_Role == Role::Dead)
                    continue;
                if (c.m_Role == Role::Creating) {
                    const int status = coop::game::GetHandleStatus(c.m_Handle);
                    const std::uintptr_t actor = status == 2 ? coop::game::ReleaseAndWakeActor(c.m_Handle) : 0;
                    if (actor != 0) {
                        c.m_Role = Role::Copy;
                        c.m_Actor = actor;
                        c.m_Id = coop::game::GetActorId(actor);
                        c.m_SeenUs = c.m_SinceUs = s_NowUs;
                        LogCopy(c, "staat er");
                    } else if (status == 2 || status == 3 || status == 5 || c.m_Handle.m_Failed) {
                        LogCopy(c, "MISLUKT");
                        if (Seen* s = Find(c.m_Hash, false))
                            s->m_Vanished = rules::MaxVanished;
                        c.m_Role = Role::Dead;
                        c.m_Hash = 0;
                    }
                    continue;
                }
                if (s_NowUs - c.m_SeenUs >= (c.m_LastLife < 0 ? FreshCopyUs : VanishUs)) {
                    if (c.m_Role == Role::Copy) {
                        LogCopy(c, c.m_LastLife == 0 ? "hier gestorven" : "vanzelf verdwenen");
                        if (Seen* s = Find(c.m_Hash, false)) {
                            s->m_NotBeforeUs = s_NowUs + AgainUs;
                            s->m_Vanished += c.m_LastLife != 0;
                        }
                    }
                    c = Copy {};
                    continue;
                }
                if (c.m_Role != Role::Copy || c.m_LastLife == 0)
                    continue; /* gaat al weg, of sterft hier : laten uitsterven */
                const Seen* s = Find(c.m_Hash, false);
                const float dist = Distance(c.m_Pos, s_PlayerPos);
                const auto view = coop::enemy_life::ViewPartner(c.m_Hash);
                std::uint64_t heard = view.m_AtUs;
                if (s != nullptr && s->m_HeardUs > heard)
                    heard = s->m_HeardUs;
                if (heard < c.m_SinceUs)
                    heard = c.m_SinceUs;
                if (s != nullptr && s->m_ActiveUs == s_NowUs)
                    Remove(c, "weg : onze eigen vijand is er nu ook");
                else if (dist > rules::KeepRadius)
                    Remove(c, "weg : te ver");
                else if (s_NowUs - heard > (dist < rules::FightRadius ? rules::FightUs : rules::SilenceUs))
                    Remove(c, "weg : de partner heeft hem niet meer");
            }
        }

        /* Laadscherm : de wereld ruimt zelf op. Wat er toch nog staat, halen wij weg. */
        void DropCopies() {
            for (Copy& c : s_Copies) {
                if (c.m_Role == Role::Free || c.m_Role == Role::Dead)
                    continue;
                if (c.m_Role == Role::Creating)
                    coop::game::CancelActorRequest(c.m_Handle);
                else if (coop::game::IsActorListed(c.m_Actor) && SameActor(c, c.m_Actor) && coop::game::GetActorState(c.m_Actor) != 3)
                    coop::game::DeleteActor(c.m_Actor);
                c = Copy {};
            }
        }

        /* ---- Vergelijken en melden ---- */

        /* Is er een andere speler zo dichtbij dat hij deze vijand ook zou moeten zien ? */
        bool OtherNear(const float pos[3]) {
            if (s_PartnerNear && Distance(pos, s_PartnerPos) <= rules::ReportRadius)
                return true;
            coop::players::Spot spot;
            for (int i = 0; coop::players::Many() && i < coop::players::Max; i++)
                if (coop::players::g_Table.SpotAt(i, s_Stage.m_Key, coop::clock::NowMs(), spot) && Distance(pos, spot.m_Pos) <= rules::ReportRadius)
                    return true;
            return false;
        }

        void Announce(Seen& s) {
            if (s_Scope.m_PeerTrack == 0 || !OtherNear(s.m_Pos))
                return;
            /* Met meer spelers zegt "een ander heeft hem" niets over de derde : dan blijven melden. */
            if (s.m_SentUs != 0 && ((s.m_ThereSinceUs != 0 && !coop::players::Many()) || s_NowUs - s.m_SentUs < rules::AnnounceUs))
                return;
            Msg msg;
            msg.m_Hash = s.m_Hash;
            std::memcpy(msg.m_Name, s.m_Name, sizeof(msg.m_Name));
            msg.m_Life = s.m_Life;
            msg.m_MaxLife = s.m_MaxLife;
            std::memcpy(msg.m_Pos, s.m_Pos, sizeof(msg.m_Pos));
            msg.m_Scope = s_Scope;
            msg.m_TimeMs = coop::clock::NowMs();
            if (g_Outgoing.Push(msg))
                s.m_SentUs = s_NowUs;
        }

        void LogDifference(Seen& s) {
            char text[96];
            const bool weFirst = s.m_HereSinceUs < s.m_ThereSinceUs;
            std::snprintf(text, sizeof(text), "bij allebei : %s eerst, verschil %.1f s", weFirst ? "wij" : "partner",
                Seconds(weFirst ? s.m_ThereSinceUs - s.m_HereSinceUs : s.m_HereSinceUs - s.m_ThereSinceUs));
            s.m_Both = true;
            LogSeen(s, text);
        }

        void Compare(Seen& s) {
            const auto view = coop::enemy_life::ViewPartner(s.m_Hash);
            const bool here = s.m_ActiveUs != 0 && s_NowUs - s.m_ActiveUs < AsleepUs;
            const bool there = (view.m_AtUs != 0 && s_NowUs - view.m_AtUs < rules::FreshUs) || (s.m_HeardUs != 0 && s_NowUs - s.m_HeardUs < HeardUs);
            const bool hadHere = s.m_HereSinceUs != 0, hadThere = s.m_ThereSinceUs != 0;
            if (here != hadHere) {
                s.m_HereSinceUs = here ? s_NowUs : 0;
                if (!here)
                    s.m_SentUs = 0;
            }
            if (there != hadThere)
                s.m_ThereSinceUs = there ? s_NowUs : 0;
            if (here && there && !(hadHere && hadThere))
                LogDifference(s);
            else if (here && !hadHere)
                LogSeen(s, "verschijnt hier");
            else if (there && !hadThere)
                LogSeen(s, "verschijnt bij de partner");
            else if (!here && hadHere)
                LogSeen(s, coop::enemy_life::IsDead(s.m_Hash) ? "hier verslagen" : s.m_ListedUs == s_NowUs ? "slaapt hier nu" : "hier weg");
            else if (!there && hadThere)
                LogSeen(s, "weg bij de partner");
            if (here)
                Announce(s);
            if (here || !there) {
                s.m_MissingUs = 0;
                return;
            }
            if (s.m_MissingUs == 0) {
                s.m_MissingUs = s_NowUs;
                return;
            }
            /* Bij de partner wel en hier niet : een kopie, als ons eigen spel hem ook na even wachten niet laat zien. */
            if (!coop::config::g_EnemyCopies || !coop::config::g_EnemyPos || !s_MainField || s.m_HeardUs == 0 || !rules::Copyable(s.m_TheirName)
                || coop::enemy_life::IsDead(s.m_Hash) || CopyOf(s.m_Hash) != nullptr || s.m_Vanished >= rules::MaxVanished
                || s_NowUs < s.m_NotBeforeUs || s_NowUs - s.m_MissingUs < rules::WaitUs || s_NowUs - s_LoadedUs < rules::LoadWaitUs)
                return;
            const float* pos = s.m_TheirPos;
            if (view.m_HasPos && s_NowUs - view.m_AtUs < rules::FreshUs)
                pos = view.m_Pos;
            if (Distance(pos, s_PlayerPos) > rules::CreateRadius)
                return;
            LogSeen(s, s.m_ListedUs != 0 && s_NowUs - s.m_ListedUs < AsleepUs ? "slaapt hier, bij de partner wakker" : "is hier niet geladen");
            Create(s, pos);
        }

        void Handle(const Msg& msg) {
            Seen* s = Find(msg.m_Hash, true);
            if (s == nullptr)
                return;
            if (s->m_Name[0] != '\0' && std::strcmp(s->m_Name, msg.m_Name) != 0 && std::strcmp(s->m_TheirName, msg.m_Name) != 0 && s_Logs++ < MaxLogs)
                Logging.Log("[botw-coop] vijandlijst : %08x is niet even sterk : hier %s (max %d), bij de partner %s (max %d)", s->m_Hash, s->m_Name,
                    s->m_MaxLife, msg.m_Name, msg.m_MaxLife);
            std::memcpy(s->m_TheirName, msg.m_Name, sizeof(s->m_TheirName));
            s->m_TheirLife = msg.m_Life;
            s->m_TheirMax = msg.m_MaxLife;
            std::memcpy(s->m_TheirPos, msg.m_Pos, sizeof(s->m_TheirPos));
            s->m_HeardUs = s_NowUs;
        }

        void Overview() {
            int both = 0, ours = 0, theirs = 0, copies = 0;
            for (const Seen& s : s_Seen) {
                if (s.m_Hash == 0)
                    continue;
                both += s.m_HereSinceUs != 0 && s.m_ThereSinceUs != 0;
                ours += s.m_HereSinceUs != 0 && s.m_ThereSinceUs == 0;
                theirs += s.m_HereSinceUs == 0 && s.m_ThereSinceUs != 0;
            }
            for (const Copy& c : s_Copies)
                copies += c.m_Role == Role::Copy;
            if (both + ours + theirs == 0)
                return;
            Logging.Log("[botw-coop] vijandlijst : overzicht %d bij allebei, %d alleen hier, %d alleen bij de partner, %d kopie(en)", both, ours, theirs,
                copies);
        }
    }

    void OnFrame() {
        s_Frames++;
        s_NowUs = coop::clock::NowUs();
        s_Stage = coop::game::ReadLoadedStage();
        if (s_Stage.m_Revision != s_StageRevision) {
            s_StageRevision = s_Stage.m_Revision;
            s_LoadedUs = s_NowUs;
            s_MainField = std::strcmp(s_Stage.m_Key, "MainField") == 0;
            DropCopies();
            for (Seen& s : s_Seen)
                s = Seen {};
        }
        s_Scope = coop::players::WorldScope(s_Stage);
        coop::game::PlayerState player;
        const bool ready = s_StageRevision != 0 && coop::game::ReadPlayer(player) && player.m_PlayerActor != 0;
        Msg msg;
        while (g_Incoming.Pop(msg))
            if (ready && msg.m_Scope.Matches(s_Scope) && !coop::flags::IsQuestLocalEnemy(msg.m_Hash, s_Stage.m_Key)
                && !coop::solo_rules::IsSolo(msg.m_Name))
                Handle(msg);
        if (!ready || s_Frames % ScanEvery != 0)
            return;
        std::memcpy(s_PlayerPos, player.m_Pos, sizeof(s_PlayerPos));
        coop::session::Sample prev, last;
        std::uint64_t updates = 0;
        s_PartnerNear = coop::session::g_Remote.Snapshot(prev, last, updates);
        if (s_PartnerNear)
            for (int k = 0; k < 3; k++)
                s_PartnerPos[k] = last.m_Mtx[4 * k + 3];
        coop::game::ForEachNamedActor(coop::game::IsEnemyName, OnActor, nullptr);
        if (coop::enemy_life::WorldStopped())
            return; /* in een menu verandert er niets */
        UpdateCopies();
        for (Seen& s : s_Seen) {
            if (s.m_Hash == 0)
                continue;
            Compare(s);
            const std::uint64_t used = s.m_ListedUs > s.m_HeardUs ? s.m_ListedUs : s.m_HeardUs;
            if (s_NowUs - used > ForgetUs && CopyOf(s.m_Hash) == nullptr)
                s = Seen {};
        }
        if (s_NowUs - s_OverviewUs >= OverviewUs) {
            s_OverviewUs = s_NowUs;
            Overview();
        }
    }

    bool IsCopy(std::uintptr_t actor) {
        for (const Copy& c : s_Copies)
            if ((c.m_Role == Role::Copy || c.m_Role == Role::Leaving) && c.m_Actor == actor && SameActor(c, actor))
                return true;
        return false;
    }

    bool Number(coop::game::ActorInfo& info) {
        if (info.m_HashId != 0)
            return false;
        for (const Copy& c : s_Copies)
            if (c.m_Role == Role::Copy && c.m_LifeSet && c.m_Actor == info.m_Actor && SameActor(c, info.m_Actor)) {
                info.m_HashId = c.m_Hash;
                return true;
            }
        return false;
    }

}
