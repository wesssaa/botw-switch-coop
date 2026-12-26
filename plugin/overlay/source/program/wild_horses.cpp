#include "wild_horses.hpp"

#include "anim_state.hpp"
#include "clock.hpp"
#include "config.hpp"
#include "enemy_life.hpp"
#include "horse.hpp"
#include "horse_seed.hpp"
#include "wild_horse_rules.hpp"

#include "lib.hpp"
#include <lib/log/logger_mgr.hpp>

#include <cmath>
#include <cstring>

/* Zie wild_horses.hpp. */
namespace coop::wild_horses {

    namespace {
        namespace rules = coop::wild_horse_rules;

        constexpr int           ScanEvery = 6;
        constexpr std::uint64_t SettleMs = 1000;    /* zo lang wachten : het hele groepje en de zadels zijn er dan */
        constexpr int           MaxLogs = 200;

        enum class Role : std::uint8_t {
            Free,
            New,        /* net gezien */
            Wild,       /* heeft een nummer en loopt mee */
            Ours,       /* onze speler zat erop : nooit volgen of weghalen */
            Ignored,    /* uit de stal, of niet bij een punt */
            Removed,    /* weggehaald, nog niet uit de lijst */
        };

        struct Horse {
            Role           m_Role = Role::Free;
            std::uintptr_t m_Actor = 0;
            std::uint32_t  m_Id = 0;
            std::uint32_t  m_Tag = 0;       /* 0 : staat zelf op de kaart */
            std::uint32_t  m_Number = 0;
            std::uint64_t  m_SinceMs = 0;
            std::uint64_t  m_SentMs = 0;
            float          m_Pos[3] = {};
            float          m_First[3] = {}; /* waar het voor het eerst stond */
            int            m_Slot = -1;     /* plaats in de kring om het punt */
            bool           m_Seen = false;
        };
        Horse s_Horses[48];

        struct Taken {
            std::uint32_t m_Number = 0;
            std::uint64_t m_SinceMs = 0, m_LastMs = 0;
        };
        Taken s_Taken[16];

        std::uint64_t s_Frames = 0, s_Stage = 0;
        int s_Logs = 0;

        Horse* Find(std::uintptr_t actor) {
            for (Horse& h : s_Horses)
                if (h.m_Role != Role::Free && h.m_Actor == actor)
                    return &h;
            return nullptr;
        }

        void Drop(Horse& h) {
            if (h.m_Role == Role::Wild)
                coop::enemy_life::Forget(h.m_Number);
            h = Horse {};
        }

        bool Scan(const coop::game::ActorInfo& info, void* user) {
            const rules::Kind kind = rules::KindOf(info.m_Name);
            if (kind == rules::Kind::None)
                return false;
            const std::uint32_t id = coop::game::GetActorId(info.m_Actor);
            Horse* h = Find(info.m_Actor);
            if (h != nullptr && h->m_Id != id) {
                Drop(*h);   /* zijn adres is nu van een ander paard */
                h = nullptr;
            }
            if (h == nullptr) {
                for (Horse& f : s_Horses)
                    if (f.m_Role == Role::Free) {
                        h = &f;
                        break;
                    }
                if (h == nullptr || id == 0)
                    return false;
                h->m_Actor = info.m_Actor;
                h->m_Id = id;
                h->m_SinceMs = *static_cast<const std::uint64_t*>(user);
                h->m_Tag = kind == rules::Kind::Herd ? rules::TagAt(info.m_Pos) : 0;
                h->m_Number = kind == rules::Kind::Placed ? info.m_HashId : 0;
                h->m_Role = h->m_Tag != 0 || h->m_Number != 0 ? Role::New : Role::Ignored;
                std::memcpy(h->m_First, info.m_Pos, sizeof(h->m_First));
            }
            std::memcpy(h->m_Pos, info.m_Pos, sizeof(h->m_Pos));
            h->m_Seen = true;
            return false;
        }

        bool InUse(std::uint32_t number) {
            for (const Horse& h : s_Horses)
                if (h.m_Role != Role::Free && h.m_Role != Role::New && h.m_Number == number)
                    return true;
            return false;
        }

        /* Is het hele groepje van dit punt er al even ? */
        bool Settled(const Horse& horse, std::uint64_t now) {
            for (const Horse& h : s_Horses)
                if (h.m_Role == Role::New && h.m_Tag == horse.m_Tag && (h.m_Tag != 0 || &h == &horse) && now - h.m_SinceMs < SettleMs)
                    return false;
            return true;
        }

        /* Het groepje van dit punt is er : welk paard staat waar in de kring ? */
        void GiveSlots(std::uint32_t tag) {
            const rules::Tag* const t = rules::Find(tag);
            int count = 0;
            for (const Horse& h : s_Horses)
                count += h.m_Role == Role::New && h.m_Tag == tag;
            for (Horse& h : s_Horses)
                if (h.m_Role == Role::New && h.m_Tag == tag)
                    h.m_Slot = t != nullptr ? coop::horse_seed::SlotAt(h.m_First[0] - t->m_Pos[0], h.m_First[2] - t->m_Pos[2], count) : 0;
        }

        void GiveNumbers(std::uint64_t now) {
            for (;;) {
                /* In de volgorde waarin het spel ze maakte. */
                Horse* next = nullptr;
                for (Horse& h : s_Horses)
                    if (h.m_Role == Role::New && Settled(h, now) && (next == nullptr || h.m_Id < next->m_Id))
                        next = &h;
                if (next == nullptr)
                    return;
                if (coop::horse::HasTack(next->m_Actor)) {
                    next->m_Role = Role::Ignored;
                    continue;
                }
                if (next->m_Tag != 0) {
                    if (next->m_Slot < 0)
                        GiveSlots(next->m_Tag);
                    int index = 0;
                    if (!InUse(rules::NumberOf(next->m_Tag, next->m_Slot)))
                        index = next->m_Slot;
                    while (index < rules::MaxPerTag && InUse(rules::NumberOf(next->m_Tag, index)))
                        index++;
                    if (index == rules::MaxPerTag) {
                        next->m_Role = Role::Ignored;
                        continue;
                    }
                    next->m_Number = rules::NumberOf(next->m_Tag, index);
                }
                next->m_Role = Role::Wild;
                if (s_Logs++ < MaxLogs)
                    Logging.Log("[botw-coop] wild paard : %s is nummer %08x van punt %08x, plaats %d, vacht %d (%.1f, %.1f, %.1f)",
                        coop::game::GetActorName(next->m_Actor), next->m_Number, next->m_Tag, next->m_Slot, coop::horse::CollarOf(next->m_Actor), static_cast<double>(next->m_Pos[0]),
                        static_cast<double>(next->m_Pos[1]), static_cast<double>(next->m_Pos[2]));
            }
        }

        void UpdateOurs(std::uint64_t now, std::uint64_t stage) {
            std::uint32_t id = 0;
            const std::uintptr_t actor = coop::horse::OwnActor(id);
            Horse* h = actor != 0 ? Find(actor) : nullptr;
            if (h != nullptr && h->m_Id == id && h->m_Role == Role::New) {
                h->m_Role = Role::Ours; /* er was nog geen nummer : dan weet ook niemand anders ervan */
                h->m_Number = 0;
            } else if (h != nullptr && h->m_Id == id && h->m_Role == Role::Wild) {
                coop::enemy_life::Forget(h->m_Number);
                h->m_Role = Role::Ours;
                if (s_Logs++ < MaxLogs)
                    Logging.Log("[botw-coop] wild paard : %08x is nu van ons", h->m_Number);
            }
            /* Ook een eerder paard dat nog los staat : anders krijgt de ander daar straks weer een wild exemplaar naast. */
            for (Horse& o : s_Horses) {
                if (o.m_Role != Role::Ours || o.m_Number == 0 || (o.m_SentMs != 0 && now - o.m_SentMs < rules::TakenEveryMs))
                    continue;
                coop::enemy_life::SeqMsg m;
                m.m_Hash = o.m_Number;
                m.m_StageRevision = stage;
                std::memcpy(m.m_Name, rules::TakenName, sizeof(rules::TakenName));
                if (coop::enemy_life::g_SeqOutgoing.Push(m))
                    o.m_SentMs = now;
            }
        }

        void RemoveTaken(std::uint64_t now) {
            coop::game::PlayerState player;
            if (!coop::game::ReadPlayer(player))
                return;
            const bool riding = coop::anim_state::Local() == coop::anim_state::Horse;
            for (const Taken& t : s_Taken) {
                if (t.m_Number == 0 || now - t.m_LastMs > rules::TakenForMs)
                    continue;
                for (Horse& h : s_Horses) {
                    if (h.m_Role != Role::Wild || h.m_Number != t.m_Number)
                        continue;
                    const float x = h.m_Pos[0] - player.m_Pos[0], y = h.m_Pos[1] - player.m_Pos[1], z = h.m_Pos[2] - player.m_Pos[2];
                    if (!rules::MayRemove(false, coop::horse::HasTack(h.m_Actor), riding, std::sqrt(x * x + y * y + z * z), now - t.m_SinceMs))
                        continue;
                    const bool ok = coop::game::DeleteActor(h.m_Actor);
                    if (s_Logs++ < MaxLogs)
                        Logging.Log("[botw-coop] wild paard : %08x is van de partner, het onze %s", h.m_Number, ok ? "is weggehaald" : "NIET weggehaald");
                    if (ok) {
                        coop::enemy_life::Forget(h.m_Number);
                        h.m_Role = Role::Removed;
                    }
                }
            }
        }

    }

    void OnFrame() {
        if (!coop::config::g_WildHorses || ++s_Frames % ScanEvery != 0)
            return;
        const auto stage = coop::game::ReadLoadedStage();
        if (stage.m_Revision != s_Stage) {
            s_Stage = stage.m_Revision;
            for (Horse& h : s_Horses)
                Drop(h);
        }
        if (stage.m_Revision == 0 || std::strcmp(stage.m_Key, "MainField") != 0)
            return;
        std::uint64_t now = coop::clock::NowMs();
        for (Horse& h : s_Horses)
            h.m_Seen = false;
        coop::game::ForEachNamedActor([](const char* name) { return rules::KindOf(name) != rules::Kind::None; }, Scan, &now);
        if (coop::game::ActorListComplete())
            for (Horse& h : s_Horses)
                if (h.m_Role != Role::Free && !h.m_Seen)
                    Drop(h);
        GiveNumbers(now);
        /* Kwam het zadel later dan het paard, dan is het toch een paard uit de stal. */
        if (s_Frames % (ScanEvery * 10) == 0)
            for (Horse& h : s_Horses)
                if (h.m_Role == Role::Wild && coop::horse::HasTack(h.m_Actor)) {
                    coop::enemy_life::Forget(h.m_Number);
                    h.m_Role = Role::Ignored;
                }
        UpdateOurs(now, stage.m_Revision);
        RemoveTaken(now);
    }

    bool Number(coop::game::ActorInfo& info) {
        if (!coop::config::g_WildHorses || rules::KindOf(info.m_Name) != rules::Kind::Herd)
            return false;
        const Horse* h = Find(info.m_Actor);
        if (h == nullptr || h->m_Role != Role::Wild || h->m_Number == info.m_HashId || h->m_Id != coop::game::GetActorId(info.m_Actor))
            return false;
        info.m_HashId = h->m_Number;
        return true;
    }

    bool IsShared(const coop::game::ActorInfo& info) {
        if (!coop::config::g_WildHorses || info.m_HashId == 0 || rules::KindOf(info.m_Name) == rules::Kind::None)
            return false;
        const Horse* h = Find(info.m_Actor);
        return h != nullptr && h->m_Role == Role::Wild && h->m_Number == info.m_HashId && h->m_Id == coop::game::GetActorId(info.m_Actor);
    }

    bool NoteTaken(std::uint32_t number, const char* name) {
        if (std::strcmp(name, rules::TakenName) != 0)
            return false;
        const std::uint64_t now = coop::clock::NowMs();
        Taken* slot = nullptr;
        for (Taken& t : s_Taken)
            if (t.m_Number == number)
                slot = &t;
        if (slot == nullptr) {
            slot = &s_Taken[0];
            for (Taken& t : s_Taken)
                if (t.m_LastMs < slot->m_LastMs)
                    slot = &t;
            *slot = Taken { number };
        }
        if (slot->m_SinceMs == 0 || now - slot->m_LastMs > rules::TakenForMs)
            slot->m_SinceMs = now;
        slot->m_LastMs = now;
        return true;
    }

}
