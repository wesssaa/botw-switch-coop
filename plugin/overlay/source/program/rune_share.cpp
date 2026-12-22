#include "rune_share.hpp"

#include "champion_fx.hpp"
#include "clock.hpp"
#include "config.hpp"
#include "game.hpp"
#include "player_damage.hpp"
#include "pvp.hpp"
#include "rune_stream.hpp"
#include "session.hpp"
#include "weapons.hpp"

#include "lib.hpp"
#include <lib/log/logger_mgr.hpp>

#include <cmath>
#include <cstring>

/* Zie rune_share.hpp. Alle adressen : 1.9.0, uit de disassembly. */
namespace coop::rune_share {

    namespace {
        std::uintptr_t Base() { return exl::util::GetMainModuleInfo().m_Total.m_Start; }

        template <typename T>
        T& At(std::uintptr_t p) { return *reinterpret_cast<T*>(p); }

        /* ---- Magnesis ----
         * Beheer : +0x318 = het onderdeel "Magne" van het voorwerp dat onze speler vasthoudt. Onderdeel : +8 acteur, +0x10
         * vlaggen (bit 0 mag gepakt worden). Zijn update per beeld laat zelf los zodra bit 0 weg is. */
        constexpr std::uintptr_t MagneMgr = 0x1e15f18;
        constexpr std::uintptr_t MagneUpdate = 0xb98ab8;
        constexpr std::uintptr_t MagneSetEnabled = 0xb98830;
        constexpr std::uintptr_t MagneMgr_Grabbed = 0x318;

        /* ---- Stasis ----
         * Een voorwerp staat stil zolang bit 6 van acteur+0x518 aan is ; het beheer (16 plekken) regelt daarnaast de
         * oplaadtijd en de klappen van onze eigen rune. Voor de partner zetten we alleen dat bit en het uiterlijk. */
        constexpr std::uintptr_t StasisMgr = 0x1e0d3a0;
        constexpr std::uintptr_t StasisMgr_Active = 0x42, StasisMgr_Slots = 0x60, StasisSlotSize = 0x320;
        constexpr int StasisSlots = 16;
        constexpr std::uintptr_t Actor_Flags = 0x518;
        constexpr std::uint32_t FrozenBit = 0x40;
        constexpr std::uintptr_t FindRecord = 0xb3e410;   /* (beheer, acteur) : klappenlijst van een stilgezet voorwerp */
        constexpr std::uintptr_t AddImpulse = 0xb8e93c;   /* (DamageManager, stoot, raakpunt, 4 getallen) */
        constexpr std::uintptr_t RecordInit = 0xb8f98c, RecordReset = 0xb8f9e0, RecordEnd = 0xb905ec;
        constexpr std::uintptr_t Record_Hits = 0x10;      /* aantal in de lijst : is dit 0, dan geeft het spel geen stoot (0xb8ffac) */
        constexpr std::uintptr_t Record_Impulse = 0x280;
        constexpr std::uintptr_t Actor_GetDamageMgr = 0x3f8; /* plek in de vtable */
        constexpr std::uintptr_t ActorEvent = 0x15211d4;  /* (acteur, 9) : geluid en effect van begin of eind, bij zijn calc */
        constexpr std::uintptr_t StartInit = 0x58194c, StartDone = 0x11d38b8, StartEffect = 0x11f58ac; /* kettingen */

        /* ---- Uiterlijk ---- */
        constexpr std::uintptr_t MaterialMgr = 0x1e43940;
        constexpr std::uintptr_t MagneColor = 0x124d220;  /* (beheer, modellen, 0..1) */
        constexpr std::uintptr_t StasisColor = 0x124ca00; /* (beheer, modellen, 0, 0..1) : geel, met meer stoot roder */
        constexpr std::uintptr_t MarkOn = 0x152a08c, MarkOff = 0x152a0b4;
        constexpr int MarkMagne = 2, MarkStasis = 8, MarkStasisAim = 0x10;
        constexpr std::uintptr_t Actor_Models = 0x4e0;
        constexpr std::uintptr_t EffectMgr = 0x1e3f2b0;   /* +0x30 : acteur met de algemene effecten */
        constexpr std::uintptr_t LookMtx = 0x1547100;
        /* Twee richtingen (straal, bovenkant van de Slate) die het spel elk beeld klaarzet (0xb99de4). De tekenstap van de
           straal leest de tweede (0x150d9a0) : staat daar 0 0 0, dan heeft de bocht geen begin en is er niets te zien. */
        constexpr std::uintptr_t DrawMgr = 0x1e58720, DrawMgr_Beam = 0x192cc;
        constexpr std::uintptr_t Effect_Params = 0x190, Params_Bend = 0x18; /* 0 = recht, 1 = volle bocht */

        constexpr std::uint64_t RepeatMs = 250;           /* stilliggend : zo vaak herhalen */
        constexpr std::uint64_t MinSendMs = 25;
        constexpr std::uint64_t LostMs = 1500;            /* niets gehoord (verbinding weg) : loslaten */
        constexpr std::uint64_t RestMs = 500, MaxLooseMs = 20000;
        constexpr int MaxLocal = 3, MaxRemote = 4;

        constexpr float ImpactSpeed = 5.0f;               /* m/s omlaag : vrije val vanaf ~1,3 m (als pvp.cpp) */
        constexpr float ImpactRadius = 1.2f, ImpactHeight = 3.2f;

        /* Wij zijn leidend. */
        struct Local {
            std::uint32_t m_Hash = 0;
            std::uintptr_t m_Actor = 0;
            Kind m_Kind = Done;
            bool m_Enemy = false;
            float m_Sent[12] = {};
            std::uint64_t m_SentMs = 0;
            float m_Ref[12] = {};
            std::uint64_t m_MovedMs = 0, m_LooseMs = 0;
        };

        /* De partner is leidend. */
        struct Remote {
            std::uint32_t m_Hash = 0;
            Kind m_Kind = Done;
            std::uintptr_t m_Actor = 0;
            bool m_Thaw = false;               /* staat stil door de partner */
            bool m_Placed = false;
            std::uint64_t m_HeardMs = 0, m_EndMs = 0;
            coop::rune_stream::Stream m_Stream;
            float m_Offset[3] = {};
            float m_Fall = 0.0f;
            std::uint64_t m_ImpactMs = 0;
        };

        Local s_Local[MaxLocal];
        Remote s_Remote[MaxRemote];
        std::uint64_t s_Stage = 0;
        std::uint32_t s_Logs = 0;
        bool Log() { return s_Logs++ < 200; }

        /* Voor de haken op de actordraden. */
        std::atomic<std::uintptr_t> s_BlockMagne[MaxRemote] {};
        std::atomic<std::uintptr_t> s_BlockedPart[MaxRemote] {};
        std::atomic<std::uintptr_t> s_RemoteFrozen { 0 };
        std::atomic<std::uint32_t> s_RemoteFrozenHash { 0 };
        std::atomic<std::uintptr_t> s_OwnFrozen { 0 };
        std::atomic<std::uint32_t> s_OwnFrozenHash { 0 };
        alignas(16) std::uint8_t s_Record[StasisSlotSize] = {};

        coop::champion_fx::Handle s_Chains, s_Beam;
        std::uint64_t s_Frames = 0, s_BeamFrame = 0;

        std::uintptr_t Manager(std::uintptr_t offset) { return At<std::uintptr_t>(Base() + offset); }

        template <typename... Args>
        void Call(std::uintptr_t offset, Args... args) {
            reinterpret_cast<void (*)(Args...)>(Base() + offset)(args...);
        }

        void Mark(std::uintptr_t actor, int bits, bool on) { Call(on ? MarkOn : MarkOff, actor, bits); }

        void GlowMagne(std::uintptr_t actor, bool on) {
            Mark(actor, MarkMagne, on);
            if (const auto models = At<std::uintptr_t>(actor + Actor_Models); models != 0)
                Call(MagneColor, Manager(MaterialMgr), models, on ? 1.0f : 0.0f);
        }

        void GlowStasis(std::uintptr_t actor, bool on) {
            if (const auto models = At<std::uintptr_t>(actor + Actor_Models); models != 0)
                Call(StasisColor, Manager(MaterialMgr), models, 0, on ? 0.01f : 0.0f);
            Mark(actor, MarkStasis, on);
            Mark(actor, MarkStasisAim, false);
        }

        /* Loopt voor elk magnetisch voorwerp, elk beeld, op de draad van dat voorwerp. */
        HOOK_DEFINE_TRAMPOLINE(MagneUpdateHook) {
            static void Callback(std::uintptr_t part) {
                const auto actor = At<std::uintptr_t>(part + 8);
                bool blocked = false;
                for (const auto& b : s_BlockMagne)
                    blocked |= actor != 0 && b.load(std::memory_order_acquire) == actor;
                std::atomic<std::uintptr_t>* slot = nullptr;
                for (auto& p : s_BlockedPart)
                    if (p.load(std::memory_order_relaxed) == part)
                        slot = &p;
                if (blocked && (At<std::uint32_t>(part + 0x10) & 1u) != 0) {
                    for (int i = 0; i < MaxRemote && slot == nullptr; i++) {
                        std::uintptr_t empty = 0;
                        if (s_BlockedPart[i].compare_exchange_strong(empty, part))
                            slot = &s_BlockedPart[i];
                    }
                    if (slot != nullptr) {
                        Call(MagneSetEnabled, part, false); /* hielden wij hem vast, dan laat Orig hieronder netjes los */
                        Orig(part);
                        if (s_RemoteFrozen.load(std::memory_order_acquire) != actor) /* Stasis heeft zijn eigen gele gloed */
                            GlowMagne(actor, true);
                        return;
                    }
                } else if (!blocked && slot != nullptr) {
                    slot->store(0, std::memory_order_relaxed);
                    Call(MagneSetEnabled, part, true);
                    GlowMagne(actor, false);
                }
                Orig(part);
            }
        };

        /* Klappen op een voorwerp dat de partner stilzette : het spel bewaart ze in onze eigen lijst, zoals bij de eigen Stasis. */
        HOOK_DEFINE_TRAMPOLINE(FindRecordHook) {
            static std::uintptr_t Callback(std::uintptr_t manager, std::uintptr_t actor) {
                const auto own = Orig(manager, actor);
                if (own != 0 || actor == 0 || s_RemoteFrozen.load(std::memory_order_acquire) != actor)
                    return own;
                return reinterpret_cast<std::uintptr_t>(s_Record);
            }
        };

        HOOK_DEFINE_TRAMPOLINE(AddImpulseHook) {
            static void Callback(std::uintptr_t dm, const float* impulse, const float* point, int a, int b, int c, int d) {
                Orig(dm, impulse, point, a, b, c, d);
                const auto actor = At<std::uintptr_t>(dm + 0x18);
                if (actor == 0 || impulse == nullptr || point == nullptr)
                    return;
                Impulse out;
                if (actor == s_OwnFrozen.load(std::memory_order_acquire))
                    out.m_Hash = s_OwnFrozenHash.load(std::memory_order_relaxed);
                else if (actor == s_RemoteFrozen.load(std::memory_order_acquire))
                    out.m_Hash = s_RemoteFrozenHash.load(std::memory_order_relaxed);
                if (out.m_Hash == 0)
                    return;
                std::memcpy(out.m_Impulse, impulse, sizeof(out.m_Impulse));
                std::memcpy(out.m_Point, point, sizeof(out.m_Point));
                out.m_Args[0] = a & 1;
                out.m_Args[1] = b & 1;
                out.m_Args[2] = c & 1;
                out.m_Args[3] = d;
                g_ImpulseOut.Push(out);
            }
        };

        bool IsFrozen(std::uintptr_t actor) { return (At<std::uint32_t>(actor + Actor_Flags) & FrozenBit) != 0; }

        void SendEvent(std::uintptr_t actor) {
            if (coop::game::GetActorState(actor) == 1)
                Call(ActorEvent, actor, 9);
        }

        void Freeze(Remote& r) {
            Call(RecordReset, static_cast<void*>(s_Record));
            s_RemoteFrozenHash.store(r.m_Hash, std::memory_order_relaxed);
            s_RemoteFrozen.store(r.m_Actor, std::memory_order_release);
            At<std::uint32_t>(r.m_Actor + Actor_Flags) |= FrozenBit;
            GlowStasis(r.m_Actor, true);
            SendEvent(r.m_Actor);
            /* Kettingen : zoals main+0x1526374, dat ze alleen voor een plek in het eigen Stasis-beheer maakt. */
            const auto effects = Manager(EffectMgr);
            if (effects != 0 && At<std::uint8_t>(effects + 0xb0) != 0 && At<std::uintptr_t>(effects + 0xa0) != 0) {
                alignas(16) std::uint8_t init[0xd0] = {};
                Call(StartInit, static_cast<void*>(init));
                coop::game::GetActorMtx(r.m_Actor, reinterpret_cast<float*>(init));
                std::memcpy(init + 0xb8, &r.m_Actor, sizeof(r.m_Actor));
                const std::uint64_t kind = 0x1b;
                std::memcpy(init + 0x90, &kind, sizeof(kind));
                s_Chains = {};
                Call(StartEffect, At<std::uintptr_t>(effects + 0xa0), &s_Chains, static_cast<void*>(init));
                Call(StartDone, static_cast<void*>(init + 0x78));
                Call(StartDone, static_cast<void*>(init + 0x60));
            }
            r.m_Thaw = true;
            if (Log())
                Logging.Log("[botw-coop] Stasis samen : %08x stilgezet door de partner (kettingen=%d)", r.m_Hash, s_Chains.m_Effect != 0);
        }

        /* alive : de acteur staat nog in de lijst. */
        void Thaw(Remote& r, bool alive) {
            r.m_Thaw = false;
            if (alive) {
                /* Volgorde van main+0xb3db40 : kleur van de stoot weg, eind-effect, en pas dan los ; de bewaarde klappen
                   geeft het spel daarna zelf aan het voorwerp. */
                if (const auto models = At<std::uintptr_t>(r.m_Actor + Actor_Models); models != 0)
                    Call(RecordEnd, static_cast<void*>(s_Record), models);
                SendEvent(r.m_Actor);
                At<std::uint32_t>(r.m_Actor + Actor_Flags) &= ~FrozenBit;
                GlowStasis(r.m_Actor, false);
            }
            coop::champion_fx::Fade(s_Chains);
            s_RemoteFrozen.store(0, std::memory_order_release);
            const auto record = reinterpret_cast<std::uintptr_t>(s_Record);
            const float* v = &At<float>(record + Record_Impulse);
            if (Log())
                Logging.Log("[botw-coop] Stasis samen : %08x weer los, %d klap(pen) verzameld, stoot (%.0f, %.0f, %.0f)", r.m_Hash,
                    At<int>(record + Record_Hits), static_cast<double>(v[0]), static_cast<double>(v[1]), static_cast<double>(v[2]));
        }

        struct Search {
            std::uint32_t m_Hash = 0;
            std::uintptr_t m_Actor = 0;
            coop::game::ActorInfo m_Found {};
            bool m_Ok = false;
        };

        bool Look(const coop::game::ActorInfo& info, void* user) {
            auto& s = *static_cast<Search*>(user);
            if (s.m_Actor != 0 ? info.m_Actor != s.m_Actor : info.m_HashId != s.m_Hash)
                return false;
            s.m_Found = info;
            s.m_Ok = info.m_Name != nullptr;
            return true;
        }

        bool FindByActor(std::uintptr_t actor, coop::game::ActorInfo& out) {
            Search s;
            s.m_Actor = actor;
            coop::game::ForEachListedActor(Look, &s);
            out = s.m_Found;
            return s.m_Ok;
        }

        bool IsEnemy(const char* name) { return std::strncmp(name, "Enemy_", 6) == 0; }

        std::uintptr_t FindByHash(std::uint32_t hash, bool& enemy) {
            Search s;
            s.m_Hash = hash;
            coop::game::ForEachListedActor(Look, &s);
            if (!s.m_Ok || coop::game::GetActorState(s.m_Found.m_Actor) != 1)
                return 0;
            enemy = IsEnemy(s.m_Found.m_Name);
            return s.m_Found.m_Actor;
        }

        Local* FindLocal(std::uint32_t hash) {
            for (Local& l : s_Local)
                if (l.m_Kind != Done && l.m_Hash == hash)
                    return &l;
            return nullptr;
        }

        Remote* FindRemote(std::uint32_t hash) {
            for (Remote& r : s_Remote)
                if (r.m_Hash != 0 && r.m_Hash == hash)
                    return &r;
            return nullptr;
        }

        float Change(const float* a, const float* b) {
            float most = 0.0f;
            for (int i = 0; i < 12; i++)
                most = std::fmax(most, std::fabs(a[i] - b[i]));
            return most;
        }

        bool Publish(Local& l, Kind kind, const float mtx[12], std::uint64_t now) {
            Move m;
            m.m_Scope.m_StageRevision = s_Stage;
            m.m_Kind = kind;
            m.m_Hash = l.m_Hash;
            m.m_TimeMs = static_cast<std::uint32_t>(now);
            std::memcpy(m.m_Mtx, mtx, sizeof(m.m_Mtx));
            if (!g_Outgoing.Push(m))
                return false;
            std::memmove(l.m_Sent, mtx, sizeof(l.m_Sent));
            l.m_SentMs = now;
            return true;
        }

        void Unblock(std::uintptr_t actor) {
            for (auto& b : s_BlockMagne)
                if (actor != 0 && b.load(std::memory_order_relaxed) == actor)
                    b.store(0, std::memory_order_release);
        }

        void EndRemote(Remote& r, const char* why) {
            if (r.m_Thaw)
                Thaw(r, coop::game::IsActorListed(r.m_Actor));
            Unblock(r.m_Actor);
            if (Log())
                Logging.Log("[botw-coop] rune samen : %08x volgt de partner niet meer (%s)", r.m_Hash, why);
            r = {};
        }

        /* Onze speler houdt dit vast of zette het stil. */
        void Take(std::uintptr_t actor, Kind kind) {
            for (Local& l : s_Local)
                if (l.m_Kind != Done && l.m_Actor == actor) {
                    if (l.m_Kind != kind) {
                        l.m_Kind = kind;
                        l.m_SentMs = 0;
                    }
                    return;
                }
            coop::game::ActorInfo info {};
            if (!FindByActor(actor, info))
                return;
            if (info.m_HashId == 0) {
                static std::uintptr_t s_Told = 0;
                if (s_Told != actor && Log())
                    Logging.Log("[botw-coop] rune samen : %s heeft geen kaartnummer, niet gedeeld", info.m_Name);
                s_Told = actor;
                return;
            }
            if (Remote* r = FindRemote(info.m_HashId)) {
                if (r->m_EndMs == 0 && (r->m_Kind == Held || r->m_Kind == Frozen))
                    return; /* de partner was eerst */
                EndRemote(*r, "wij nemen het over");
            }
            for (Local& l : s_Local) {
                if (l.m_Kind != Done)
                    continue;
                l = {};
                l.m_Hash = info.m_HashId;
                l.m_Actor = actor;
                l.m_Kind = kind;
                l.m_Enemy = IsEnemy(info.m_Name);
                if (Log())
                    Logging.Log("[botw-coop] rune samen : wij %s %s %08x", kind == Held ? "pakken" : "zetten stil :", info.m_Name, info.m_HashId);
                return;
            }
        }

        std::uintptr_t GrabbedActor() {
            const auto mgr = Manager(MagneMgr);
            if (mgr == 0)
                return 0;
            const auto part = At<std::uintptr_t>(mgr + MagneMgr_Grabbed);
            if (part == 0 || !coop::game::CanReadMemory(part, 0x18))
                return 0;
            const auto actor = At<std::uintptr_t>(part + 8);
            return actor != 0 && coop::game::IsActorListed(actor) ? actor : 0;
        }

        std::uintptr_t OwnFrozenActor() {
            const auto mgr = Manager(StasisMgr);
            if (mgr == 0 || (At<std::uint8_t>(mgr + StasisMgr_Active) == 0 && s_OwnFrozen.load(std::memory_order_relaxed) == 0))
                return 0;
            for (int i = 0; i < StasisSlots; i++) {
                const auto actor = coop::game::ReadLinkedActor(mgr + StasisMgr_Slots + StasisSlotSize * i);
                if (actor != 0 && s_RemoteFrozen.load(std::memory_order_relaxed) != actor && coop::game::IsActorListed(actor) && IsFrozen(actor))
                    return actor;
            }
            return 0;
        }

        void UpdateLocal(std::uint64_t now, bool partner) {
            const auto grabbed = GrabbedActor();
            if (!partner) {
                for (Local& l : s_Local)
                    l = {};
                s_OwnFrozen.store(0, std::memory_order_release);
                return;
            }
            const auto frozen = OwnFrozenActor();
            if (grabbed != 0)
                Take(grabbed, Held);
            if (frozen != 0)
                Take(frozen, Frozen);
            std::uintptr_t shared = 0;
            for (Local& l : s_Local) {
                if (l.m_Kind == Done)
                    continue;
                coop::game::ActorInfo info {};
                if (!FindByActor(l.m_Actor, info) || info.m_HashId != l.m_Hash) {
                    if (Publish(l, Done, l.m_Sent, now))
                        l = {};
                    continue;
                }
                float mtx[12];
                coop::game::GetActorMtx(l.m_Actor, mtx);
                if (l.m_Kind != Loose && l.m_Actor != grabbed && l.m_Actor != frozen) {
                    if (l.m_Enemy) { /* een vijand gaat terug naar zijn eigen regels */
                        if (Publish(l, Done, mtx, now))
                            l = {};
                        continue;
                    }
                    l.m_Kind = Loose;
                    l.m_LooseMs = l.m_MovedMs = now;
                    l.m_SentMs = 0;
                    std::memcpy(l.m_Ref, mtx, sizeof(mtx));
                }
                if (l.m_Actor == frozen && l.m_Kind == Frozen) {
                    shared = frozen;
                    s_OwnFrozenHash.store(l.m_Hash, std::memory_order_relaxed);
                }
                if (Change(mtx, l.m_Ref) > 0.02f) {
                    std::memcpy(l.m_Ref, mtx, sizeof(mtx));
                    l.m_MovedMs = now;
                }
                if (l.m_Kind == Loose && (now - l.m_MovedMs > RestMs || now - l.m_LooseMs > MaxLooseMs)) {
                    if (!Publish(l, Done, mtx, now))
                        continue;
                    if (Log())
                        Logging.Log("[botw-coop] rune samen : %08x ligt stil, leiding losgelaten", l.m_Hash);
                    l = {};
                    continue;
                }
                if (now - l.m_SentMs >= RepeatMs || (now - l.m_SentMs >= MinSendMs && Change(mtx, l.m_Sent) > 0.002f))
                    Publish(l, l.m_Kind, mtx, now);
            }
            s_OwnFrozen.store(shared, std::memory_order_release);
        }

        void Accept(const Move& m, std::uint64_t now) {
            const bool holds = m.m_Kind == Held || m.m_Kind == Frozen;
            if (Local* l = FindLocal(m.m_Hash)) {
                if (!holds && l->m_Kind != Loose)
                    return; /* wij namen het over terwijl het bij hem nog bewoog */
                if (Log())
                    Logging.Log("[botw-coop] rune samen : %08x is van de partner, wij laten los", m.m_Hash);
                *l = {};
            }
            Remote* r = FindRemote(m.m_Hash);
            if (r == nullptr) {
                if (m.m_Kind == Done)
                    return;
                for (Remote& free : s_Remote)
                    if (free.m_Hash == 0) {
                        r = &free;
                        break;
                    }
                if (r == nullptr)
                    return;
                *r = {};
                r->m_Hash = m.m_Hash;
                if (Log())
                    Logging.Log("[botw-coop] rune samen : %08x volgt de partner (soort %u)", m.m_Hash, m.m_Kind);
            }
            r->m_HeardMs = now;
            r->m_Stream.Push(m.m_TimeMs, m.m_Mtx, now);
            if (m.m_Kind == Done) {
                if (r->m_EndMs == 0)
                    r->m_EndMs = now + static_cast<std::uint64_t>(r->m_Stream.DelayMs()) + 50; /* eerst de laatste stand bereiken */
                return;
            }
            r->m_EndMs = 0;
            r->m_Kind = static_cast<Kind>(m.m_Kind);
        }

        /* Schade als het voorwerp van de partner op onze speler valt. Los van "elkaar raken" : dit is gewone schade. */
        void CheckImpact(Remote& r, const float mtx[12], const float velocity[3], std::uint64_t now) {
            const float speed = std::fmax(-velocity[1], r.m_Fall);
            r.m_Fall = -velocity[1];
            if (speed < ImpactSpeed || now - r.m_ImpactMs < 1500)
                return;
            coop::game::PlayerState st;
            if (!coop::game::ReadPlayer(st))
                return;
            const float dx = mtx[3] - st.m_Pos[0], dy = mtx[7] - st.m_Pos[1], dz = mtx[11] - st.m_Pos[2];
            if (dx * dx + dz * dz > ImpactRadius * ImpactRadius || dy < -0.2f || dy > ImpactHeight)
                return;
            int life = -1, maxLife = -1;
            std::uintptr_t lifePtr = 0;
            if (!coop::game::GetPlayerLife(life, maxLife, lifePtr) || lifePtr == 0 || life <= 0)
                return;
            r.m_ImpactMs = now;
            const int damage = static_cast<int>(std::fmin(speed, 40.0f));
            /* Raakte het spel de speler hier zelf al, dan weigert het deze tweede klap (tijd na een klap). */
            const float from[3] = { mtx[3], mtx[7], mtx[11] };
            if (!coop::player_damage::ApplyReaction(damage, coop::pvp::Natural, from))
                *reinterpret_cast<int*>(lifePtr) = life - damage < 0 ? 0 : life - damage;
            if (Log())
                Logging.Log("[botw-coop] rune samen : %08x viel op onze speler (%.1f m/s), %d kwart", r.m_Hash, static_cast<double>(speed), damage);
        }

        void Follow(Remote& r, std::uint64_t now) {
            if (now - r.m_HeardMs > LostMs) {
                EndRemote(r, "niets meer gehoord");
                return;
            }
            const bool ended = r.m_EndMs != 0 && now >= r.m_EndMs;
            bool enemy = false;
            const auto actor = FindByHash(r.m_Hash, enemy);
            if (actor != r.m_Actor) {
                if (r.m_Thaw)
                    Thaw(r, coop::game::IsActorListed(r.m_Actor));
                Unblock(r.m_Actor);
                r.m_Actor = actor;
                r.m_Placed = false;
            }
            float target[12], velocity[3];
            if (!r.m_Stream.At(now, target, velocity) || actor == 0) {
                if (ended)
                    EndRemote(r, "klaar");
                return;
            }

            /* Zolang hij het vasthoudt of stilzet kan onze Magnesis het niet pakken ; ligt het los, dan weer wel. */
            s_BlockMagne[&r - s_Remote].store(r.m_Kind == Loose || r.m_EndMs != 0 ? 0 : actor, std::memory_order_release);

            if (r.m_Thaw && r.m_EndMs != 0) {
                /* Klaar zonder nog een stand onderweg : niet meer op zijn plek zetten, dat nam de bewaarde stoot weer weg. */
                EndRemote(r, "Stasis voorbij");
                return;
            }
            const bool freeze = r.m_Kind == Frozen && r.m_EndMs == 0;
            if (!freeze && r.m_Thaw)
                Thaw(r, true);
            if (!enemy) {
                float have[12];
                coop::game::GetActorMtx(actor, have);
                if (!r.m_Placed) {
                    r.m_Placed = true;
                    /* Lag onze kopie iets anders, dan schuift ze er in een paar beelden naartoe. */
                    const float d[3] = { have[3] - target[3], have[7] - target[7], have[11] - target[11] };
                    const bool close = d[0] * d[0] + d[1] * d[1] + d[2] * d[2] < 9.0f;
                    for (int i = 0; i < 3; i++)
                        r.m_Offset[i] = close ? d[i] : 0.0f;
                }
                for (int i = 0; i < 3; i++) {
                    r.m_Offset[i] *= 0.8f;
                    target[i * 4 + 3] += r.m_Offset[i];
                }
                if (!freeze || Change(have, target) > 0.01f) {
                    if (coop::game::SetActorBodyTransform(actor, target) != 0)
                        coop::game::SetActorCharacterPos(actor, target, false);
                    coop::game::SetActorBodyVelocity(actor, velocity);
                    if (freeze) /* de natuurkunde staat uit en neemt de plek niet over */
                        coop::game::SetActorMtx(actor, target);
                }
                if (!freeze)
                    CheckImpact(r, target, velocity, now);
            }
            if (freeze && !r.m_Thaw && !IsFrozen(actor)) {
                for (Remote& other : s_Remote)
                    if (&other != &r && other.m_Thaw)
                        Thaw(other, coop::game::IsActorListed(other.m_Actor)); /* een klappenlijst, dus een tegelijk */
                Freeze(r);
            } else if (r.m_Thaw && !IsFrozen(actor)) {
                At<std::uint32_t>(actor + Actor_Flags) |= FrozenBit; /* onze eigen Stasis liet net alles los */
            }
            if (ended)
                EndRemote(r, "ligt stil");
        }

        void ApplyImpulses(const coop::session::SpatialScope& scope) {
            Impulse in;
            while (g_ImpulseIn.Pop(in)) {
                if (!in.m_Scope.Matches(scope))
                    continue;
                std::uintptr_t actor = 0;
                if (const Local* l = FindLocal(in.m_Hash); l != nullptr && l->m_Kind == Frozen)
                    actor = l->m_Actor;
                else if (const Remote* r = FindRemote(in.m_Hash); r != nullptr && r->m_Thaw)
                    actor = r->m_Actor;
                if (actor == 0 || !coop::game::IsActorListed(actor) || !IsFrozen(actor))
                    continue;
                const auto getDm = At<std::uintptr_t>(At<std::uintptr_t>(actor) + Actor_GetDamageMgr);
                const auto dm = reinterpret_cast<std::uintptr_t (*)(std::uintptr_t)>(getDm)(actor);
                if (dm == 0)
                    continue;
                /* Derde getal 1 (elke wapenklap, 0xbdc0ec) : "de schade zet zichzelf nog in de lijst". Die schade is er alleen bij
                   wie sloeg ; hier dus 0, anders blijft de lijst leeg en geeft het spel straks geen stoot. */
                AddImpulseHook::Orig(dm, in.m_Impulse, in.m_Point, in.m_Args[0], in.m_Args[1], 0, in.m_Args[3]);
                if (Log())
                    Logging.Log("[botw-coop] Stasis samen : klap van de partner op %08x erbij", in.m_Hash);
            }
        }

        void Reset() {
            for (Local& l : s_Local)
                l = {};
            for (Remote& r : s_Remote)
                if (r.m_Hash != 0)
                    EndRemote(r, "wereld geladen");
            s_OwnFrozen.store(0, std::memory_order_release);
            Move m;
            while (g_Incoming.Pop(m)) {
            }
            Impulse i;
            while (g_ImpulseIn.Pop(i)) {
            }
        }
    }

    void Install() {
        Call(RecordInit, static_cast<void*>(s_Record));
        MagneUpdateHook::InstallAtOffset(MagneUpdate);
        FindRecordHook::InstallAtOffset(FindRecord);
        AddImpulseHook::InstallAtOffset(AddImpulse);
    }

    bool Owns(std::uint32_t hashId) {
        return hashId != 0 && (FindLocal(hashId) != nullptr || Follows(hashId));
    }

    bool Follows(std::uint32_t hashId) {
        return hashId != 0 && FindRemote(hashId) != nullptr;
    }

    void OnFrame() {
        if (!coop::game::IsSupported())
            return;
        s_Frames++;
        if (s_Beam.m_Effect != 0 && s_Frames - s_BeamFrame > 1)
            coop::champion_fx::Fade(s_Beam);
        const auto stage = coop::game::ReadLoadedStage();
        if (stage.m_Revision != s_Stage) {
            /* Nieuwe wereld : de onderdelen van de oude bestaan niet meer. */
            s_Stage = stage.m_Revision;
            for (auto& p : s_BlockedPart)
                p.store(0, std::memory_order_relaxed);
            Reset();
            return;
        }
        if (!coop::config::g_RuneShare || stage.m_Revision == 0 || !coop::game::IsWorldReady()) {
            Reset();
            return;
        }
        const auto now = coop::clock::NowMs();
        const auto scope = coop::session::g_Remote.ScopeInStage(stage);
        Move m;
        while (g_Incoming.Pop(m))
            if (m.m_Scope.Matches(scope))
                Accept(m, now);
        UpdateLocal(now, scope.m_PeerTrack != 0 && coop::session::g_Remote.IsActive());
        for (Remote& r : s_Remote)
            if (r.m_Hash != 0)
                Follow(r, now);
        ApplyImpulses(scope);
    }

    void OnFramePuppet(const float puppetMtx[12]) {
        const Remote* held = nullptr;
        for (const Remote& r : s_Remote)
            if (r.m_Hash != 0 && r.m_Kind == Held && r.m_EndMs == 0 && r.m_Actor != 0)
                held = &r;
        if (held == nullptr)
            return; /* OnFrame laat de straal doven */

        /* Begin : bovenkant van de Slate (midden + een halve Y-as, main+0xb99c18), anders voor de borst van de pop. */
        float slate[12];
        const bool shown = coop::weapons::PuppetSlate(slate);
        if (!shown) {
            std::memcpy(slate, puppetMtx, sizeof(slate));
            for (int i = 0; i < 3; i++)
                slate[i * 4 + 3] += puppetMtx[i * 4 + 1] * 0.8f + puppetMtx[i * 4 + 2] * 0.5f;
        }
        float mtx[12];
        coop::game::GetActorMtx(held->m_Actor, mtx);
        float from[3], dir[3], up[3], length = 0.0f;
        for (int i = 0; i < 3; i++) {
            from[i] = slate[i * 4 + 3] + slate[i * 4 + 1] * 0.5f;
            dir[i] = mtx[i * 4 + 3] - from[i];
            up[i] = slate[i * 4 + 2];
            length += dir[i] * dir[i];
        }
        length = std::sqrt(length);
        if (length < 0.1f)
            return;
        for (float& v : dir)
            v /= length;

        if (!coop::champion_fx::Alive(s_Beam)) {
            const auto effects = Manager(EffectMgr);
            const auto user = coop::champion_fx::EffectUser(effects != 0 ? At<std::uintptr_t>(effects + 0x30) : 0);
            if (user == 0)
                return;
            s_Beam = {};
            coop::champion_fx::Create(user, "MagneConnect", s_Beam);
            if (Log())
                Logging.Log("[botw-coop] rune samen : straal van de partner naar %08x (gemaakt=%d, Slate=%d)", held->m_Hash,
                    s_Beam.m_Effect != 0, shown);
            if (!coop::champion_fx::Alive(s_Beam))
                return;
        }
        float beam[12];
        Call(LookMtx, static_cast<float*>(beam), static_cast<const float*>(dir), static_cast<const float*>(up), static_cast<const float*>(from), 0);
        const auto e = s_Beam.m_Effect; /* velden zoals main+0xd40bb8 ze elk beeld zet */
        std::memcpy(reinterpret_cast<void*>(e + 0xc0), beam, sizeof(beam));
        At<float>(e + 0xb4) = At<float>(e + 0xb8) = At<float>(e + 0xbc) = 1.0f;
        At<float>(e + 0x10c) = 1.0f;
        At<float>(e + 0x110) = length;
        At<std::uint32_t>(e + 0x180) |= 0x408;
        if (const auto params = At<std::uintptr_t>(e + Effect_Params); params != 0)
            At<float>(params + Params_Bend) = 0.0f;
        const auto magne = Manager(MagneMgr);
        const auto draw = Manager(DrawMgr);
        if (draw != 0 && (magne == 0 || At<std::uintptr_t>(magne + MagneMgr_Grabbed) == 0)) { /* onze eigen straal gaat voor */
            float* const shared = &At<float>(draw + DrawMgr_Beam);
            const float size = std::sqrt(slate[1] * slate[1] + slate[5] * slate[5] + slate[9] * slate[9]);
            for (int i = 0; i < 3; i++) {
                shared[i] = dir[i];
                shared[3 + i] = size > 0.01f ? slate[i * 4 + 1] / size : dir[i];
            }
        }
        s_BeamFrame = s_Frames;
    }

}
