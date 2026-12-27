#include "rune_share.hpp"

#include "bombs.hpp"
#include "champion_fx.hpp"
#include "clock.hpp"
#include "config.hpp"
#include "enemy_life.hpp"
#include "game.hpp"
#include "log_budget.hpp"
#include "player_damage.hpp"
#include "pvp.hpp"
#include "rune_stream.hpp"
#include "players.hpp"
#include "player_rows.hpp"
#include "session.hpp"
#include "solo_rules.hpp"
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
        constexpr std::uintptr_t StasisMgr_Slots = 0x60, StasisSlotSize = 0x320;
        constexpr int StasisSlots = 16;
        constexpr std::uintptr_t Actor_Flags = 0x518;
        constexpr std::uint32_t FrozenBit = 0x40;
        constexpr std::uintptr_t FindRecord = 0xb3e410;   /* (beheer, acteur) : klappenlijst van een stilgezet voorwerp */
        constexpr std::uintptr_t AddImpulse = 0xb8e93c;   /* (DamageManager, stoot, raakpunt, 4 getallen) */
        constexpr std::uintptr_t RecordInit = 0xb8f98c, RecordReset = 0xb8f9e0, RecordEnd = 0xb905ec;
        constexpr std::uintptr_t Record_Hits = 0x10;      /* aantal in de lijst : is dit 0, dan geeft het spel geen stoot (0xb8ffac) */
        constexpr std::uintptr_t Record_HitCount = 0x27c, Record_HasImpulse = 0x27d, Record_NoArrow = 0x27e, Record_Impulse = 0x280, Record_Point = 0x28c;
        constexpr std::uintptr_t RecordPower = 0xb8fabc;  /* (klappenlijst, acteur) : 0..1, van geel naar rood */
        constexpr std::uintptr_t DamageMgr_Record = 0x220;
        /* Een plek : +0 verwijzing naar het voorwerp, +0x10 klappenlijst, +0x2b0 richtingspijl (effect BitaLocked_Vector, beeld en
           geluid), +0x2e0 slot. De pijl kiest zijn kleur (geel, oranje, rood) bij het starten uit de kracht ; plaats, richting en
           lengte zet het spel zelf (Matrix 0) : elk beeld, maar alleen voor de plekken in het beheer. */
        constexpr std::uintptr_t Slot_Record = 0x10, Slot_Arrow = 0x2b0, Slot_Lock = 0x2e0;
        constexpr std::uintptr_t LinkInit = 0x1517aa8, LinkSet = 0x1517e60, LinkClear = 0x1517f8c, LockInit = 0x151c;
        constexpr std::uintptr_t StartArrow = 0xb3e5f8;   /* (beheer, acteur, klappenlijst) : nieuwe pijl, na elke klap */
        constexpr std::uintptr_t PlaceArrow = 0xb3cedc;   /* (plek) */
        constexpr std::uintptr_t StopArrow = 0x675e8c;    /* (plek + Slot_Arrow) */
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
            std::uint32_t m_Id = 0;            /* van m_Actor : na het laden kan er een andere acteur op dat adres staan */
            bool m_Thaw = false;               /* staat stil door de partner */
            bool m_Placed = false;
            bool m_Enemy = false;
            std::uint64_t m_HeardMs = 0, m_EndMs = 0;
            coop::rune_stream::Stream m_Stream;
            int m_From = 0;                    /* wie het vasthoudt */
            float m_Offset[3] = {};
            float m_Last[3] = {};              /* plek volgens de partner : de straal wijst daarheen, ook zonder kopie hier */
            bool m_HasLast = false;
            float m_Fall = 0.0f;
            std::uint64_t m_ImpactMs = 0;
            Sum m_Sum;                         /* laatste RSUM ; m_Hash 0 : geen, of al getoond */
        };

        Local s_Local[MaxLocal];
        Remote s_Remote[MaxRemote];
        std::uint64_t s_Stage = 0;
        coop::log_budget::Budget s_Logs { 200 };
        bool Log() { return s_Logs.Allow(); } /* alleen op de speldraad */

        /* Voor de haken op de actordraden. */
        std::atomic<std::uintptr_t> s_BlockMagne[MaxRemote] {};
        std::atomic<std::uintptr_t> s_BlockedPart[MaxRemote] {}, s_BlockedActor[MaxRemote] {};
        std::atomic<std::uintptr_t> s_RemoteFrozen { 0 };
        std::atomic<std::uint32_t> s_RemoteFrozenHash { 0 };
        std::atomic<std::uintptr_t> s_OwnFrozen { 0 };
        std::atomic<std::uint32_t> s_OwnFrozenHash { 0 };
        alignas(16) std::uint8_t s_Slot[StasisSlotSize] = {}; /* nagemaakte plek voor het voorwerp van de partner */
        std::uint8_t* const s_Record = s_Slot + Slot_Record;
        std::atomic<std::uint64_t> s_OwnHitMs { 0 };

        constexpr int Pops = coop::players::Max; /* 0 : de maat */
        coop::champion_fx::Handle s_Chains, s_Beam[Pops];
        std::uint64_t s_Frames = 0, s_BeamFrame[Pops] = {};
        float s_HeldRise[Pops] = {};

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
                        if (s_BlockedPart[i].compare_exchange_strong(empty, part)) {
                            slot = &s_BlockedPart[i];
                            s_BlockedActor[i].store(actor, std::memory_order_release);
                        }
                    }
                    if (slot != nullptr) {
                        Call(MagneSetEnabled, part, false); /* hielden wij hem vast, dan laat Orig hieronder netjes los */
                        Orig(part);
                        if (s_RemoteFrozen.load(std::memory_order_acquire) != actor) /* Stasis heeft zijn eigen gele gloed */
                            GlowMagne(actor, true);
                        return;
                    }
                } else if (!blocked && slot != nullptr) {
                    s_BlockedActor[slot - s_BlockedPart].store(0, std::memory_order_relaxed);
                    slot->store(0, std::memory_order_release);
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

        /* Het spel zoekt de plek op bij de klappenlijst en kent alleen de 16 van het beheer (vergelijkt beheer+0x70 enzovoort).
           Voor onze eigen plek krijgt het een beheer dat er 0x60 voor begint : dan is het de eerste. Verder leest het daar niets. */
        HOOK_DEFINE_TRAMPOLINE(StartArrowHook) {
            static void Callback(std::uintptr_t manager, std::uintptr_t actor, std::uintptr_t record) {
                if (record != reinterpret_cast<std::uintptr_t>(s_Record))
                    Orig(manager, actor, record);
                else if (s_RemoteFrozen.load(std::memory_order_acquire) == actor)
                    Orig(reinterpret_cast<std::uintptr_t>(s_Slot) - StasisMgr_Slots, actor, record);
            }
        };

        HOOK_DEFINE_TRAMPOLINE(AddImpulseHook) {
            static void Callback(std::uintptr_t dm, const float* impulse, const float* point, int a, int b, int c, int d) {
                const auto actor = At<std::uintptr_t>(dm + 0x18);
                Impulse out;
                if (actor != 0 && impulse != nullptr && point != nullptr) {
                    if (actor == s_OwnFrozen.load(std::memory_order_acquire))
                        out.m_Hash = s_OwnFrozenHash.load(std::memory_order_relaxed);
                    else if (actor == s_RemoteFrozen.load(std::memory_order_acquire))
                        out.m_Hash = s_RemoteFrozenHash.load(std::memory_order_relaxed);
                }
                if (out.m_Hash == 0) {
                    Orig(dm, impulse, point, a, b, c, d);
                    return;
                }
                if (d == -1 && coop::bombs::FromPartnerBlast(point, impulse) != 0) {
                    /* De kopie van zijn bom : zijn eigen bom raakt het voorwerp ook in zijn wereld en die stoot krijgen wij als
                       RIMP. Hier dus een klap zonder stoot, anders vliegt het bij allebei twee keer zo hard weg. */
                    const float none[3] = {};
                    Orig(dm, none, point, 0, b, c, d);
                    return;
                }
                Orig(dm, impulse, point, a, b, c, d);
                out.m_Scope.m_StageRevision = s_Stage;
                std::memcpy(out.m_Impulse, impulse, sizeof(out.m_Impulse));
                std::memcpy(out.m_Point, point, sizeof(out.m_Point));
                out.m_Args[0] = a & 1;
                out.m_Args[1] = b & 1;
                out.m_Args[2] = c & 1;
                out.m_Args[3] = d;
                s_OwnHitMs.store(coop::clock::NowMs(), std::memory_order_relaxed);
                g_ImpulseOut.Push(out);
            }
        };

        bool IsFrozen(std::uintptr_t actor) { return (At<std::uint32_t>(actor + Actor_Flags) & FrozenBit) != 0; }

        void SendEvent(std::uintptr_t actor) {
            if (coop::game::GetActorState(actor) == 1)
                Call(ActorEvent, actor, 9);
        }

        /* Bit weg en meteen de natuurkunde los : dat laatste doet het spel alleen bij zijn eigen eindbericht. */
        void Unfreeze(std::uintptr_t actor) {
            SendEvent(actor);
            At<std::uint32_t>(actor + Actor_Flags) &= ~FrozenBit;
            coop::game::ReleaseActorBodies(actor);
            GlowStasis(actor, false);
        }

#ifdef COOP_TEST_KIT
        /* Proef : wat doet een voorwerp nadat de partner het losliet. */
        struct Watch {
            std::uint32_t m_Hash = 0, m_Id = 0;
            std::uintptr_t m_Actor = 0;
            const char* m_Why = "";
            float m_From[3] = {};
            std::uint64_t m_StartMs = 0;
            bool m_Told = false;
        };
        Watch s_Watch[MaxRemote];

        void LogBody(const char* when, std::uint32_t hash, std::uintptr_t actor) {
            const auto b = coop::game::ReadActorBody(actor);
            Logging.Log("[botw-coop] proef wekken : %08x %s : beweging=%d wakker=%d vast=%d", hash, when, b.m_Motion, b.m_Awake, b.m_Fixed);
        }

        void StartWatch(std::uint32_t hash, std::uintptr_t actor, std::uint32_t id, const char* why) {
            Watch* w = nullptr;
            for (Watch& x : s_Watch) {
                if (x.m_Hash == hash)
                    return; /* Stasis los en meteen daarna klaar : een keer meten */
                if (x.m_Hash == 0)
                    w = &x;
            }
            if (w == nullptr)
                return;
            *w = { hash, id, actor, why, {}, coop::clock::NowMs(), false };
            coop::game::GetActorPos(actor, w->m_From);
            LogBody(why, hash, actor);
        }

        void RunWatch(std::uint64_t now) {
            for (Watch& w : s_Watch) {
                if (w.m_Hash == 0)
                    continue;
                if (!coop::game::IsSameActor(w.m_Actor, w.m_Id)) {
                    w = {};
                    continue;
                }
                if (!w.m_Told && now - w.m_StartMs >= 100) {
                    w.m_Told = true;
                    LogBody("na 0,1 s", w.m_Hash, w.m_Actor);
                }
                if (now - w.m_StartMs < 1000)
                    continue;
                float at[3];
                coop::game::GetActorPos(w.m_Actor, at);
                const float d[3] = { at[0] - w.m_From[0], at[1] - w.m_From[1], at[2] - w.m_From[2] };
                LogBody("na 1 s", w.m_Hash, w.m_Actor);
                Logging.Log("[botw-coop] proef wekken : %08x (%s) na 1 s %.2f m verplaatst, waarvan %.2f m omhoog", w.m_Hash, w.m_Why,
                    static_cast<double>(std::sqrt(d[0] * d[0] + d[1] * d[1] + d[2] * d[2])), static_cast<double>(d[1]));
                w = {};
            }
        }
#endif

        /* slot : een plek, van het beheer of de onze. */
        void EndArrow(std::uintptr_t slot) {
            const auto& arrow = At<coop::champion_fx::Pair>(slot + Slot_Arrow);
            if (coop::champion_fx::Alive(arrow.m_Visual))
                Call(StopArrow, slot + Slot_Arrow);
            At<coop::champion_fx::Pair>(slot + Slot_Arrow) = {};
        }

        void Freeze(Remote& r) {
            static bool s_Ready = false;
            if (!s_Ready) {
                s_Ready = true; /* zoals main+0xb3c51c */
                Call(LinkInit, static_cast<void*>(s_Slot));
                Call(RecordInit, static_cast<void*>(s_Record));
                Call(LockInit, static_cast<void*>(s_Slot + Slot_Lock));
            }
            Call(RecordReset, static_cast<void*>(s_Record));
            EndArrow(reinterpret_cast<std::uintptr_t>(s_Slot));
            Call(LinkSet, static_cast<void*>(s_Slot), r.m_Actor, 0);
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

        /* Het voorwerp van deze volger bestaat nog, en het is nog hetzelfde. */
        bool Here(const Remote& r) { return r.m_Actor != 0 && coop::game::IsSameActor(r.m_Actor, r.m_Id); }

        void Thaw(Remote& r) {
            r.m_Thaw = false;
            if (Here(r)) {
                /* Volgorde van main+0xb3db40 : kleur van de stoot weg, eind-effect, en pas dan los ; de bewaarde klappen
                   geeft het spel daarna zelf aan het voorwerp. */
                if (const auto models = At<std::uintptr_t>(r.m_Actor + Actor_Models); models != 0)
                    Call(RecordEnd, static_cast<void*>(s_Record), models);
#ifdef COOP_TEST_KIT
                StartWatch(r.m_Hash, r.m_Actor, r.m_Id, "Stasis los");
#endif
                Unfreeze(r.m_Actor);
            }
            coop::champion_fx::Fade(s_Chains);
            s_RemoteFrozen.store(0, std::memory_order_release);
            EndArrow(reinterpret_cast<std::uintptr_t>(s_Slot));
            Call(LinkClear, static_cast<void*>(s_Slot));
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
            if (enemy && coop::solo_rules::IsSolo(s.m_Found.m_Name))
                return 0; /* eigen exemplaar : Stasis van de partner raakt alleen de zijne */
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
                Thaw(r);
            Unblock(r.m_Actor);
            if (!r.m_Enemy && Here(r)) {
                /* Hing het stil in de lucht, dan slaapt het ; de zwaartekracht pakt het pas als het wakker is. */
#ifdef COOP_TEST_KIT
                StartWatch(r.m_Hash, r.m_Actor, r.m_Id, "losgelaten");
#endif
                coop::game::WakeActorBody(r.m_Actor);
            }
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
            if (!FindByActor(actor, info) || coop::solo_rules::IsSolo(info.m_Name))
                return;
            if (info.m_HashId == 0) {
                static std::uintptr_t s_Told = 0;
                if (s_Told != actor && Log())
                    Logging.Log("[botw-coop] rune samen : %s heeft geen kaartnummer, niet gedeeld", info.m_Name);
                s_Told = actor;
                return;
            }
            if (Remote* r = FindRemote(info.m_HashId)) {
                /* De partner was eerst ; alleen onze Stasis gaat voor zijn Magnesis, anders staat het hier stil en daar niet. */
                if (r->m_EndMs == 0 && (r->m_Kind == Frozen || (r->m_Kind == Held && kind == Held)))
                    return;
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

        bool LookOwnFrozen(const coop::game::ActorInfo& info, void* user) {
            if (!IsFrozen(info.m_Actor) || s_RemoteFrozen.load(std::memory_order_relaxed) == info.m_Actor)
                return false;
            *static_cast<std::uintptr_t*>(user) = info.m_Actor;
            return true;
        }

        std::uintptr_t OwnFrozenActor(std::uint64_t now) {
            const auto mgr = Manager(StasisMgr);
            if (mgr != 0)
                for (int i = 0; i < StasisSlots; i++) {
                    const auto actor = coop::game::ReadLinkedActor(mgr + StasisMgr_Slots + StasisSlotSize * i);
                    if (actor != 0 && s_RemoteFrozen.load(std::memory_order_relaxed) != actor && coop::game::IsActorListed(actor) && IsFrozen(actor))
                        return actor;
                }
            /* In de speelsessie van 22-12-2026 is geen enkele Stasis gedeeld. Staat er niets in het beheer, dan telt het bit van
             * het voorwerp zelf : dat is waarmee het spel het stilzet. */
            static std::uint64_t s_Next = 0;
            static std::uintptr_t s_Found = 0;
            if (now >= s_Next) {
                s_Next = now + 100;
                s_Found = 0;
                coop::game::ForEachListedActor(LookOwnFrozen, &s_Found);
                static std::uintptr_t s_Told = 0;
                if (s_Found != 0 && s_Told != s_Found && Log())
                    Logging.Log("[botw-coop] rune samen : Stasis gevonden aan het voorwerp zelf, niet in het beheer");
                s_Told = s_Found;
            }
            return s_Found != 0 && coop::game::IsActorListed(s_Found) && IsFrozen(s_Found) ? s_Found : 0;
        }

#ifdef COOP_TEST_KIT
        bool LookFrozen(const coop::game::ActorInfo& info, void* user) {
            if (IsFrozen(info.m_Actor)) {
                Logging.Log("[botw-coop] proef stasis : %s %08x staat stil (acteur %lx)", info.m_Name, info.m_HashId, static_cast<unsigned long>(info.m_Actor));
                ++*static_cast<int*>(user);
            }
            return false; /* doorzoeken */
        }

        /* Meetregel : wat staat er stil volgens de acteurs, en wat zegt het Stasis-beheer ? */
        void ProbeStasis(std::uint64_t now) {
            static std::uint64_t s_Next = 0;
            static int s_Left = 200;
            if (now < s_Next || s_Left <= 0)
                return;
            s_Next = now + 700;
            int count = 0;
            coop::game::ForEachListedActor(LookFrozen, &count);
            if (count == 0)
                return;
            s_Left--;
            const auto mgr = Manager(StasisMgr);
            if (mgr == 0) {
                Logging.Log("[botw-coop] proef stasis : geen beheer");
                return;
            }
            const auto b = [&](int o) { return static_cast<unsigned>(At<std::uint8_t>(mgr + o)); };
            Logging.Log("[botw-coop] proef stasis : beheer %lx, +40: %02x %02x %02x %02x %02x %02x %02x %02x", static_cast<unsigned long>(mgr),
                b(0x40), b(0x41), b(0x42), b(0x43), b(0x44), b(0x45), b(0x46), b(0x47));
            for (int i = 0; i < StasisSlots; i++)
                if (const auto actor = coop::game::ReadLinkedActor(mgr + StasisMgr_Slots + StasisSlotSize * i))
                    Logging.Log("[botw-coop] proef stasis : plek %d acteur %lx", i, static_cast<unsigned long>(actor));
        }
#endif

        /* Wij zijn de leider : onze opgetelde stoot is de pijl die de ander ook ziet. */
        void SendSum(std::uint32_t hash, std::uintptr_t actor, std::uint64_t now) {
            static Sum s_Sent;
            static std::uint64_t s_SentMs = 0;
            const auto mgr = Manager(StasisMgr);
            const auto record = mgr != 0 && g_SumCap.load(std::memory_order_relaxed) ? FindRecordHook::Orig(mgr, actor) : 0;
            if (record == 0 || At<std::uint8_t>(record + Record_HasImpulse) == 0)
                return;
            Sum sum;
            sum.m_Scope.m_StageRevision = s_Stage;
            sum.m_Hash = hash;
            sum.m_Hits = At<std::uint8_t>(record + Record_HitCount);
            std::memcpy(sum.m_Impulse, &At<float>(record + Record_Impulse), sizeof(sum.m_Impulse));
            std::memcpy(sum.m_Point, &At<float>(record + Record_Point), sizeof(sum.m_Point));
            const bool changed = sum.m_Hash != s_Sent.m_Hash || std::memcmp(sum.m_Impulse, s_Sent.m_Impulse, sizeof(sum.m_Impulse)) != 0;
            if ((!changed && now - s_SentMs < 1000) || !g_SumOut.Push(sum))
                return;
            s_Sent = sum;
            s_SentMs = now;
            if (changed && Log())
                Logging.Log("[botw-coop] Stasis samen : pijl op %08x gedeeld, stoot (%.0f, %.0f, %.0f), %u klap(pen)", hash,
                    static_cast<double>(sum.m_Impulse[0]), static_cast<double>(sum.m_Impulse[1]), static_cast<double>(sum.m_Impulse[2]), sum.m_Hits);
        }

        void UpdateLocal(std::uint64_t now, bool partner) {
            const auto grabbed = GrabbedActor();
            if (!partner) {
                for (Local& l : s_Local)
                    l = {};
                s_OwnFrozen.store(0, std::memory_order_release);
                return;
            }
            const auto frozen = OwnFrozenActor(now);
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
                    s_OwnFrozenHash.store(l.m_Hash, std::memory_order_relaxed);
                    shared = frozen;
                    SendSum(l.m_Hash, frozen, now);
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
                    coop::enemy_life::NoteRuneMoved(l.m_Hash); /* de gewone regels bewaken de eindplaats */
                    l = {};
                    continue;
                }
                if (now - l.m_SentMs >= RepeatMs || (now - l.m_SentMs >= MinSendMs && Change(mtx, l.m_Sent) > 0.002f))
                    Publish(l, l.m_Kind, mtx, now);
            }
            /* Zette hij het ook stil, maar de partner was eerst : onze klappen tellen bij hem mee. */
            if (shared == 0 && frozen != 0)
                for (const Remote& r : s_Remote)
                    if (r.m_Hash != 0 && r.m_Actor == frozen && r.m_Kind == Frozen) {
                        s_OwnFrozenHash.store(r.m_Hash, std::memory_order_relaxed);
                        shared = frozen;
                    }
            s_OwnFrozen.store(shared, std::memory_order_release);
        }

        void Accept(const Move& m, std::uint64_t now) {
            const bool holds = m.m_Kind == Held || m.m_Kind == Frozen;
            if (Local* l = FindLocal(m.m_Hash)) {
                if (l->m_Kind != Loose && (!holds || (m.m_Kind == Held && l->m_Kind == Frozen)))
                    return; /* wij namen het over ; dit was nog onderweg */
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
            if (r->m_From != m.m_From) {
                if (r->m_From != 0 && m.m_Kind == Done)
                    return; /* van de vorige ; een ander heeft het nu vast */
                r->m_From = m.m_From;
                r->m_Stream = {}; /* zijn klok loopt anders */
            }
            r->m_HeardMs = now;
            if (!holds && r->m_Kind == Frozen && !r->m_Thaw && Here(*r) && IsFrozen(r->m_Actor)) {
                /* Onze eigen Stasis zat er ook nog op : zijn einde telt voor allebei, anders blijft het hier in de lucht staan. */
                if (const auto record = Manager(StasisMgr) != 0 ? FindRecordHook::Orig(Manager(StasisMgr), r->m_Actor) : 0; record != 0)
                    EndArrow(record - Slot_Record);
                Unfreeze(r->m_Actor);
                if (Log())
                    Logging.Log("[botw-coop] Stasis samen : %08x ook hier los, de partner was eerst", r->m_Hash);
            }
            r->m_Stream.Push(m.m_TimeMs, m.m_Mtx, now);
            if (m.m_Kind == Done) {
                if (r->m_EndMs == 0)
                    r->m_EndMs = now + static_cast<std::uint64_t>(r->m_Stream.DelayMs()) + 50; /* eerst de laatste stand bereiken */
                return;
            }
            r->m_EndMs = 0;
            r->m_Kind = static_cast<Kind>(m.m_Kind);
            if (r->m_Kind != Frozen)
                r->m_Sum = {};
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
            const auto id = actor != 0 ? coop::game::GetActorId(actor) : 0;
            r.m_Enemy = enemy;
            if (actor != r.m_Actor || id != r.m_Id) {
                if (r.m_Thaw)
                    Thaw(r);
                Unblock(r.m_Actor);
                r.m_Actor = actor;
                r.m_Id = id;
                r.m_Placed = false;
            }
            float target[12], velocity[3];
            const bool known = r.m_Stream.At(now, target, velocity);
            if (known) {
                for (int i = 0; i < 3; i++)
                    r.m_Last[i] = target[i * 4 + 3];
                r.m_HasLast = true;
            }
            if (!known || actor == 0) {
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
                Thaw(r);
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
            bool taken = false; /* een andere speler houdt al iets stil : om de beurt overnemen zou elk beeld wisselen */
            for (const Remote& other : s_Remote)
                taken |= &other != &r && other.m_Thaw && other.m_From != r.m_From && other.m_Kind == Frozen && other.m_EndMs == 0;
            if (freeze && !taken && !r.m_Thaw && !IsFrozen(actor)) {
                for (Remote& other : s_Remote)
                    if (&other != &r && other.m_Thaw)
                        Thaw(other); /* een klappenlijst, dus een tegelijk */
                Freeze(r);
            } else if (r.m_Thaw && !IsFrozen(actor)) {
                At<std::uint32_t>(actor + Actor_Flags) |= FrozenBit; /* onze eigen Stasis liet net alles los */
            }
            if (r.m_Thaw)
                Call(PlaceArrow, static_cast<void*>(s_Slot)); /* doet niets zolang er geen pijl is */
            if (ended)
                EndRemote(r, "ligt stil");
        }

        std::uintptr_t DamageMgr(std::uintptr_t actor) {
            const auto get = At<std::uintptr_t>(At<std::uintptr_t>(actor) + Actor_GetDamageMgr);
            return reinterpret_cast<std::uintptr_t (*)(std::uintptr_t)>(get)(actor);
        }

        /* De stoot van de leider geldt : sloegen we tegelijk, of kwam het voorwerp hier later in beeld, dan telde het hier anders op. */
        void ApplySums(const coop::session::SpatialScope& scope, std::uint64_t now) {
            Sum in;
            while (g_SumIn.Pop(in))
                if (Remote* r = FindRemote(in.m_Hash); r != nullptr && r->m_Kind == Frozen && in.m_Scope.Matches(scope))
                    r->m_Sum = in;
            /* Net zelf geslagen : wacht tot de leider die klap ook heeft, anders springt de pijl even terug. */
            if (now - s_OwnHitMs.load(std::memory_order_relaxed) < 800)
                return;
            for (Remote& r : s_Remote) {
                if (r.m_Hash == 0 || r.m_Sum.m_Hash == 0 || r.m_Kind != Frozen || r.m_EndMs != 0 || !Here(r) || !IsFrozen(r.m_Actor))
                    continue;
                const auto mgr = Manager(StasisMgr);
                const auto record = mgr != 0 ? FindRecordHook::Callback(mgr, r.m_Actor) : 0;
                const auto dm = record != 0 ? DamageMgr(r.m_Actor) : 0;
                if (dm == 0)
                    continue;
                const Sum sum = r.m_Sum;
                r.m_Sum = {};
                float* const have = &At<float>(record + Record_Impulse);
                float size = 0.0f, off = 0.0f;
                for (int i = 0; i < 3; i++) {
                    size += sum.m_Impulse[i] * sum.m_Impulse[i];
                    off += (sum.m_Impulse[i] - have[i]) * (sum.m_Impulse[i] - have[i]);
                }
                if (size <= 0.0f || (At<std::uint8_t>(record + Record_HasImpulse) != 0 && off <= size * 0.0004f
                    && At<std::uint8_t>(record + Record_NoArrow) == 0))
                    continue; /* hetzelfde, op 2 % na, en onze pijl staat er al */
                std::memcpy(have, sum.m_Impulse, sizeof(sum.m_Impulse));
                std::memcpy(&At<float>(record + Record_Point), sum.m_Point, sizeof(sum.m_Point));
                At<std::uint8_t>(record + Record_HitCount) = static_cast<std::uint8_t>(sum.m_Hits);
                At<std::uint8_t>(record + Record_HasImpulse) = 1;
                At<std::uint8_t>(record + Record_NoArrow) = 0;
                if (At<std::uintptr_t>(dm + DamageMgr_Record) == 0)
                    At<std::uintptr_t>(dm + DamageMgr_Record) = record; /* hieruit leest het spel de kracht voor de kleur */
                const float power = reinterpret_cast<float (*)(std::uintptr_t, std::uintptr_t)>(Base() + RecordPower)(record, r.m_Actor);
                if (const auto models = At<std::uintptr_t>(r.m_Actor + Actor_Models); models != 0)
                    Call(StasisColor, Manager(MaterialMgr), models, 0, power);
                StartArrowHook::Callback(mgr, r.m_Actor, record);
                if (Log())
                    Logging.Log("[botw-coop] Stasis samen : pijl van de partner op %08x, stoot (%.0f, %.0f, %.0f), kracht %.2f, %u klap(pen)", r.m_Hash,
                        static_cast<double>(have[0]), static_cast<double>(have[1]), static_cast<double>(have[2]), static_cast<double>(power), sum.m_Hits);
            }
        }

#ifdef COOP_TEST_KIT
        /* Proef : staat de richtingspijl er bij ons, en waar ? */
        void ProbeArrow(std::uint64_t now) {
            static std::uint64_t s_Next = 0;
            if (now < s_Next || s_RemoteFrozen.load(std::memory_order_relaxed) == 0)
                return;
            s_Next = now + 1000;
            const auto& arrow = *reinterpret_cast<const coop::champion_fx::Pair*>(s_Slot + Slot_Arrow);
            if (!coop::champion_fx::Alive(arrow.m_Visual) || !coop::game::CanReadMemory(arrow.m_Visual.m_Effect + 0xb4, 0x3c)) {
                Logging.Log("[botw-coop] proef pijl : geen richtingspijl");
                return;
            }
            const auto e = arrow.m_Visual.m_Effect;
            Logging.Log("[botw-coop] proef pijl : plek (%.1f, %.1f, %.1f), richting (%.2f, %.2f, %.2f), lengte %.1f", static_cast<double>(At<float>(e + 0xcc)),
                static_cast<double>(At<float>(e + 0xdc)), static_cast<double>(At<float>(e + 0xec)), static_cast<double>(At<float>(e + 0xc8)),
                static_cast<double>(At<float>(e + 0xd8)), static_cast<double>(At<float>(e + 0xe8)), static_cast<double>(At<float>(e + 0xbc)));
        }
#endif

        void ApplyImpulses(const coop::session::SpatialScope& scope) {
            Impulse in;
            while (g_ImpulseIn.Pop(in)) {
                if (!in.m_Scope.Matches(scope))
                    continue;
                std::uintptr_t actor = 0;
                if (const Local* l = FindLocal(in.m_Hash); l != nullptr && l->m_Kind == Frozen)
                    actor = l->m_Actor;
                else if (const Remote* r = FindRemote(in.m_Hash); r != nullptr && r->m_Kind == Frozen && Here(*r))
                    actor = r->m_Actor;
                if (actor == 0 || !coop::game::IsActorListed(actor) || !IsFrozen(actor))
                    continue;
                const auto dm = DamageMgr(actor);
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
            Sum s;
            while (g_SumIn.Pop(s)) {
            }
        }
    }

    void Install() {
        MagneUpdateHook::InstallAtOffset(MagneUpdate);
        FindRecordHook::InstallAtOffset(FindRecord);
        AddImpulseHook::InstallAtOffset(AddImpulse);
        StartArrowHook::InstallAtOffset(StartArrow);
    }

    bool HoldsMetal() { return coop::game::IsSupported() && GrabbedActor() != 0; }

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
        for (int pop = 0; pop < Pops; pop++)
            if (s_Beam[pop].m_Effect != 0 && s_Frames - s_BeamFrame[pop] > 1)
                coop::champion_fx::Fade(s_Beam[pop]);
        const auto stage = coop::game::ReadLoadedStage();
        if (stage.m_Revision != s_Stage) {
            /* Nieuwe wereld : de onderdelen van de oude bestaan niet meer. */
            s_Stage = stage.m_Revision;
            for (auto& p : s_BlockedPart)
                p.store(0, std::memory_order_relaxed);
            for (auto& a : s_BlockedActor)
                a.store(0, std::memory_order_relaxed);
            Reset();
            return;
        }
        for (int i = 0; i < MaxRemote; i++) /* weg terwijl de partner het vasthield : de plek komt weer vrij */
            if (const auto a = s_BlockedActor[i].load(std::memory_order_acquire); a != 0 && !coop::game::IsActorListed(a)) {
                s_BlockedActor[i].store(0, std::memory_order_relaxed);
                s_BlockedPart[i].store(0, std::memory_order_release);
            }
        if (!coop::config::g_RuneShare || stage.m_Revision == 0 || !coop::game::IsWorldReady()) {
            Reset();
            return;
        }
        const auto now = coop::clock::NowMs();
        const auto scope = coop::players::WorldScope(stage);
#ifdef COOP_TEST_KIT
        ProbeStasis(now);
        RunWatch(now);
#endif
        Move m;
        while (g_Incoming.Pop(m))
            if (m.m_Scope.Matches(scope))
                Accept(m, now);
        UpdateLocal(now, scope.m_PeerTrack != 0 && (coop::session::g_Remote.IsActive() || coop::players::Many()));
        for (Remote& r : s_Remote)
            if (r.m_Hash != 0)
                Follow(r, now);
        ApplyImpulses(scope);
        ApplySums(scope, now);
#ifdef COOP_TEST_KIT
        ProbeArrow(now);
#endif
    }

    float RemoteHeldRise(int pop) { return s_HeldRise[pop]; }

    void OnFramePuppet(const float puppetMtx[12]) {
        float slate[12];
        const bool shown = coop::weapons::PuppetSlate(slate);
        ShowBeam(0, coop::session::g_Remote.Id(), puppetMtx, shown ? slate : nullptr);
    }

    void ShowBeam(int pop, int from, const float puppetMtx[12], const float* seen) {
        const Remote* held = nullptr;
        for (const Remote& r : s_Remote)
            if (r.m_Hash != 0 && r.m_From == from && r.m_Kind == Held && r.m_EndMs == 0 && (r.m_Actor != 0 || r.m_HasLast))
                held = &r;
        if (held == nullptr) {
            s_HeldRise[pop] = 0.0f;
            return; /* OnFrame laat de straal doven */
        }

        /* Begin : bovenkant van de Slate (midden + een halve Y-as, main+0xb99c18), anders voor de borst van de pop. */
        float slate[12];
        const bool shown = seen != nullptr;
        if (shown)
            std::memcpy(slate, seen, sizeof(slate));
        else {
            std::memcpy(slate, puppetMtx, sizeof(slate));
            for (int i = 0; i < 3; i++)
                slate[i * 4 + 3] += puppetMtx[i * 4 + 1] * 0.8f + puppetMtx[i * 4 + 2] * 0.5f;
        }
        float to[3] = { held->m_Last[0], held->m_Last[1], held->m_Last[2] };
        if (held->m_Actor != 0) {
            float mtx[12];
            coop::game::GetActorMtx(held->m_Actor, mtx);
            for (int i = 0; i < 3; i++)
                to[i] = mtx[i * 4 + 3];
        }
        float start[3], dir[3], up[3], length = 0.0f;
        for (int i = 0; i < 3; i++) {
            start[i] = slate[i * 4 + 3] + slate[i * 4 + 1] * 0.5f;
            dir[i] = to[i] - start[i];
            up[i] = slate[i * 4 + 2];
            length += dir[i] * dir[i];
        }
        length = std::sqrt(length);
        if (length < 0.1f)
            return;
        for (float& v : dir)
            v /= length;
        s_HeldRise[pop] = dir[1];

        auto& line = s_Beam[pop];
        if (!coop::champion_fx::Alive(line)) {
            const auto effects = Manager(EffectMgr);
            const auto user = coop::champion_fx::EffectUser(effects != 0 ? At<std::uintptr_t>(effects + 0x30) : 0);
            if (user == 0)
                return;
            line = {};
            coop::champion_fx::Create(user, "MagneConnect", line);
            if (Log())
                Logging.Log("[botw-coop] rune samen : straal van de partner naar %08x (gemaakt=%d, Slate=%d)", held->m_Hash,
                    line.m_Effect != 0, shown);
            if (!coop::champion_fx::Alive(line))
                return;
        }
        float beam[12];
        Call(LookMtx, static_cast<float*>(beam), static_cast<const float*>(dir), static_cast<const float*>(up), static_cast<const float*>(start), 0);
        const auto e = line.m_Effect; /* velden zoals main+0xd40bb8 ze elk beeld zet */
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
        s_BeamFrame[pop] = s_Frames;
    }

}
