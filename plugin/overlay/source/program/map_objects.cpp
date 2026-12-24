#include "map_objects.hpp"

#include "game.hpp"

#include "lib.hpp"

#include <algorithm>
#include <atomic>
#include <cstring>

/* Zie map_objects.hpp. Adressen en velden van 1.9.0, gelezen in de code van het spel. */
namespace coop::map_objects {

    namespace {
        constexpr std::uintptr_t PlacementMessage = 0x153caa4; /* (PlacementMgr, draad, bericht) */
        constexpr std::uintptr_t ShouldSpawn = 0x10ad16c;      /* (object) */
        constexpr std::uintptr_t TrySpawn = 0x10ac588;         /* (PreActorMgr, object, bool, bool groep) */
        constexpr std::uintptr_t SetDrawEnabled = 0x1541844, DisableCollision = 0x15417fc, GroupObjectGone = 0x10abc28;

        constexpr std::uintptr_t Mgr_PreActors = 0x1f0, Mgr_Flags = 0x684;
        constexpr std::uint32_t Mgr_NoSpawn = 1u << 1 | 1u << 16 | 1u << 19;
        constexpr std::uintptr_t Mgr_Pending = 0x16c;          /* bit per bericht, uit aan het einde van PlacementMessage */
        constexpr std::uintptr_t PlacementOff = 0x1e95480;     /* bit 3 : PlacementMessage doet niets */

        constexpr std::uintptr_t Pre_Table = 0x68, Pre_Infos = 0x4b0, InfoSize = 0x1a0;
        constexpr int Groups = 10, MaxInfos = 0x1770;
        constexpr std::uint32_t Info_Placed = 1u << 15, Info_Ready = 1u << 4; /* het spel eist ze allebei (main+0x10ad5b0, +0x10ad63c) */

        constexpr std::uintptr_t ObjectSize = 0x70;
        constexpr std::uintptr_t Obj_Info = 0x4, Obj_Proc = 0x38, Obj_Links = 0x40, Links_Group = 0x58, Obj_Hash = 0x58, Obj_Pos = 0x5c;
        constexpr std::uint32_t Obj_Drawn = 1u << 3 | 1u << 18, Obj_Busy = 1u << 16, Obj_Spawning = 1u << 31;
        constexpr std::uint32_t Obj_NotNearPlayer = 1u << 22, Obj_Cut = 1u << 10 | 1u << 20;

        enum State { Free, Asked, Working, Done };
        struct Job {
            std::atomic<int> m_State { Free };
            float            m_Player[3] = {};
            float            m_Radius = 0.0f;
            std::uint32_t    m_World = 0;
            Answer           m_Answer;
        };
        Job s_Jobs[8];
        std::uint32_t s_World = 0; /* telt op bij laden : een antwoord van ervoor telt niet meer. Speldraad. */

        template <typename T>
        T Get(std::uintptr_t address) { return *reinterpret_cast<const T*>(address); }
        std::uintptr_t Main(std::uintptr_t offset) { return exl::util::modules::GetTargetOffset(offset); }

        Result Handle(std::uintptr_t mgr, std::uintptr_t pre, std::uintptr_t obj, Job& job) {
            auto* flags = reinterpret_cast<std::uint32_t*>(obj);
            std::memcpy(job.m_Answer.m_Pos, reinterpret_cast<const void*>(obj + Obj_Pos), sizeof(job.m_Answer.m_Pos));
            if (Get<std::uintptr_t>(obj + Obj_Proc) != 0 || (*flags & Obj_Spawning) != 0)
                return Result::Busy;
            if ((*flags & Obj_Drawn) == 0)
                return Result::NotFound;
            /* Hetzelfde slot als het spel (main+0x10ad5c8). */
            if ((__atomic_fetch_or(flags, Obj_Busy, __ATOMIC_SEQ_CST) & Obj_Busy) != 0)
                return Result::Busy;
            const float dx = job.m_Answer.m_Pos[0] - job.m_Player[0], dy = job.m_Answer.m_Pos[1] - job.m_Player[1],
                        dz = job.m_Answer.m_Pos[2] - job.m_Player[2];
            const auto index = Get<std::uint16_t>(obj + Obj_Info);
            const std::uint32_t info = index < MaxInfos ? Get<std::uint32_t>(pre + Pre_Infos + index * InfoSize) : 0;
            Result result = Get<std::uintptr_t>(obj + Obj_Proc) != 0 ? Result::Busy : Result::Hidden; /* net voor het slot nog gemaakt */
            if (result == Result::Hidden && dx * dx + dy * dy + dz * dz <= job.m_Radius * job.m_Radius && (info & Info_Placed) != 0 && (info & Info_Ready) != 0) {
                __atomic_fetch_and(flags, ~Obj_NotNearPlayer, __ATOMIC_SEQ_CST);
                if (reinterpret_cast<bool (*)(std::uintptr_t)>(Main(ShouldSpawn))(obj)
                    && reinterpret_cast<bool (*)(std::uintptr_t, std::uintptr_t, bool, bool)>(Main(TrySpawn))(pre, obj, false, true))
                    result = Result::Spawned;
                else if (Get<std::uintptr_t>(obj + Obj_Proc) != 0 || (*flags & Obj_Spawning) != 0)
                    result = Result::Busy;
            }
            if (result == Result::Hidden) {
                reinterpret_cast<void (*)(std::uintptr_t, std::uintptr_t, bool)>(Main(SetDrawEnabled))(mgr, obj, false);
                reinterpret_cast<void (*)(std::uintptr_t, std::uintptr_t)>(Main(DisableCollision))(mgr, obj);
                __atomic_fetch_or(flags, Obj_Cut, __ATOMIC_SEQ_CST);
                const auto links = Get<std::uintptr_t>(obj + Obj_Links);
                if (const auto group = links != 0 ? Get<std::uintptr_t>(links + Links_Group) : 0; group != 0)
                    reinterpret_cast<void (*)(std::uintptr_t, std::uintptr_t)>(Main(GroupObjectGone))(group, obj);
            }
            __atomic_fetch_and(flags, ~Obj_Busy, __ATOMIC_SEQ_CST);
            return result;
        }

        void Work(std::uintptr_t mgr) {
            const auto pre = Get<std::uintptr_t>(mgr + Mgr_PreActors);
            if (pre == 0 || (Get<std::uint32_t>(mgr + Mgr_Flags) & Mgr_NoSpawn) != 0)
                return; /* de vraag blijft staan */
            const auto table = Get<std::uintptr_t>(pre + Pre_Table);
            if (table == 0)
                return;
            Job* jobs[8];
            int count = 0;
            for (Job& j : s_Jobs) {
                int asked = Asked;
                if (j.m_State.compare_exchange_strong(asked, Working, std::memory_order_acq_rel))
                    jobs[count++] = &j;
            }
            int left = count;
            bool found[8] = {};
            for (int g = 0; g < Groups && left > 0; g++) {
                /* sead::ObjArray : plaats +0, objecten +8, aantal +0x10. */
                const std::uintptr_t array = table + 8 + g * 0x20;
                const auto size = Get<std::int32_t>(array), used = Get<std::int32_t>(array + 0x10);
                const auto objects = Get<std::uintptr_t>(array + 8);
                const int n = used < size ? used : size;
                if (objects == 0 || n <= 0 || n > 0x100000)
                    continue;
                for (int i = 0; i < n && left > 0; i++) {
                    const std::uintptr_t obj = objects + i * ObjectSize;
                    const auto hash = Get<std::uint32_t>(obj + Obj_Hash);
                    for (int k = 0; k < count; k++)
                        if (!found[k] && jobs[k]->m_Answer.m_Hash == hash) {
                            jobs[k]->m_Answer.m_Result = Handle(mgr, pre, obj, *jobs[k]);
                            /* Een oud, ontladen object met hetzelfde nummer telt niet : verder zoeken. */
                            if (jobs[k]->m_Answer.m_Result != Result::NotFound) {
                                found[k] = true;
                                left--;
                            }
                        }
                }
            }
            for (int k = 0; k < count; k++)
                jobs[k]->m_State.store(Done, std::memory_order_release);
        }

        /* Vrij -> (speldraad) klaar -> (plaatsingsdraad, per bericht een stukje) bezig -> klaar ... vrij. */
        enum SweepState { SweepIdle, SweepReady, SweepBusy };
        constexpr int SweepObjects = 4096, SweepHides = 4; /* per bericht */
        std::atomic<int>  s_Sweep { SweepIdle };
        std::atomic<bool> s_SweepStop { false };
        std::uint32_t     s_SweepList[MaxSweep];
        int               s_SweepCount = 0, s_SweepGroup = 0, s_SweepIndex = 0;
        constexpr std::uint32_t MaxSwept = 64;
        Answer                     s_Swept[MaxSwept];
        std::atomic<std::uint32_t> s_SweptHead { 0 }, s_SweptTail { 0 };

        /* true : het hele kaartgebied gehad. */
        bool SweepPart(std::uintptr_t mgr) {
            const auto pre = Get<std::uintptr_t>(mgr + Mgr_PreActors);
            if (pre == 0 || (Get<std::uint32_t>(mgr + Mgr_Flags) & Mgr_NoSpawn) != 0)
                return false;
            const auto table = Get<std::uintptr_t>(pre + Pre_Table);
            if (table == 0)
                return false;
            int looked = 0, hidden = 0;
            for (; s_SweepGroup < Groups; s_SweepGroup++, s_SweepIndex = 0) {
                const std::uintptr_t array = table + 8 + s_SweepGroup * 0x20;
                const auto size = Get<std::int32_t>(array), used = Get<std::int32_t>(array + 0x10);
                const auto objects = Get<std::uintptr_t>(array + 8);
                const int n = used < size ? used : size;
                if (objects == 0 || n <= 0 || n > 0x100000)
                    continue;
                for (; s_SweepIndex < n; s_SweepIndex++) {
                    const auto head = s_SweptHead.load(std::memory_order_relaxed), next = (head + 1) % MaxSwept;
                    if (looked++ >= SweepObjects || hidden >= SweepHides || next == s_SweptTail.load(std::memory_order_acquire))
                        return false;
                    const std::uintptr_t obj = objects + s_SweepIndex * ObjectSize;
                    const auto hash = Get<std::uint32_t>(obj + Obj_Hash);
                    if (hash == 0 || !std::binary_search(s_SweepList, s_SweepList + s_SweepCount, hash))
                        continue;
                    Job job; /* straal 0 : nooit laten maken */
                    job.m_Answer.m_Hash = hash;
                    job.m_Answer.m_Result = Handle(mgr, pre, obj, job);
                    if (job.m_Answer.m_Result != Result::Hidden)
                        continue;
                    hidden++;
                    s_Swept[head] = job.m_Answer;
                    s_SweptHead.store(next, std::memory_order_release);
                }
            }
            return true;
        }

        void Sweep(std::uintptr_t mgr) {
            int ready = SweepReady;
            if (!s_Sweep.compare_exchange_strong(ready, SweepBusy, std::memory_order_acq_rel))
                return;
            const bool done = s_SweepStop.load(std::memory_order_acquire) || SweepPart(mgr);
            s_Sweep.store(done ? SweepIdle : SweepReady, std::memory_order_release);
        }

        HOOK_DEFINE_TRAMPOLINE(PlacementMessageHook) {
            static void Callback(std::uintptr_t mgr, std::uintptr_t thread, std::uint64_t message) {
                const auto id = static_cast<std::uint32_t>(message);
                const bool held = id < 16 && (Get<std::uint16_t>(mgr + Mgr_Pending) >> id & 1) != 0 && (Get<std::uint16_t>(Main(PlacementOff)) & 8) == 0;
                bool asked = false;
                for (const Job& j : s_Jobs)
                    asked |= j.m_State.load(std::memory_order_relaxed) == Asked;
                if (held && asked)
                    Work(mgr);
                if (held)
                    Sweep(mgr);
                Orig(mgr, thread, message);
            }
        };
    }

    bool Ask(std::uint32_t hash, const float pos[3], float spawnRadius) {
        for (Job& j : s_Jobs)
            if (j.m_State.load(std::memory_order_acquire) == Free) {
                j.m_Answer = Answer {};
                j.m_Answer.m_Hash = hash;
                std::memcpy(j.m_Player, pos, sizeof(j.m_Player));
                j.m_Radius = spawnRadius;
                j.m_World = s_World;
                j.m_State.store(Asked, std::memory_order_release);
                return true;
            }
        return false;
    }

    bool Take(Answer& out) {
        for (Job& j : s_Jobs)
            if (j.m_State.load(std::memory_order_acquire) == Done) {
                out = j.m_Answer;
                const bool fresh = j.m_World == s_World;
                j.m_State.store(Free, std::memory_order_release);
                if (fresh)
                    return true;
            }
        return false;
    }

    bool StartSweep(const std::uint32_t* hashes, int count) {
        if (count > MaxSweep || s_Sweep.load(std::memory_order_acquire) != SweepIdle)
            return false;
        std::copy(hashes, hashes + count, s_SweepList);
        s_SweepCount = count;
        s_SweepGroup = s_SweepIndex = 0;
        s_SweepStop.store(false, std::memory_order_relaxed);
        s_Sweep.store(SweepReady, std::memory_order_release);
        return true;
    }

    bool TakeSwept(Answer& out) {
        const auto tail = s_SweptTail.load(std::memory_order_relaxed);
        if (tail == s_SweptHead.load(std::memory_order_acquire))
            return false;
        out = s_Swept[tail];
        s_SweptTail.store((tail + 1) % MaxSwept, std::memory_order_release);
        return true;
    }

    void Cancel() {
        s_SweepStop.store(true, std::memory_order_release);
        for (Answer old; TakeSwept(old);) { }
        for (Job& j : s_Jobs) {
            int asked = Asked;
            j.m_State.compare_exchange_strong(asked, Free, std::memory_order_acq_rel);
        }
        s_World++;
        for (Answer old; Take(old);) { }
    }

    void Install() {
        PlacementMessageHook::InstallAtOffset(PlacementMessage);
    }

}
