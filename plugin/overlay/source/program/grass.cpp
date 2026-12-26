#include "grass.hpp"

#include "player_rows.hpp"

#include "config.hpp"
#include "game.hpp"
#include "log_budget.hpp"
#include "pvp.hpp"

#include "lib.hpp"
#include <lib/log/logger_mgr.hpp>

#include <cmath>
#include <cstring>

/* Zie grass.hpp. Adressen van 1.9.0, gelezen in de code van het spel. */
namespace coop::grass {

    namespace {
        constexpr std::uintptr_t ApplyGrass = 0x1493d0c;   /* (gras, beschrijving) */
        constexpr std::uintptr_t CalcFireGrid = 0x13a0fd4; /* (raster), een keer per beeld */
        constexpr std::uintptr_t ActivateCell = 0x13a2648; /* (raster, int[2] binnen het raster) */
        constexpr std::uintptr_t FindCell = 0x13a376c;     /* (raster, int[2] in de wereld) */
        constexpr std::uintptr_t TeraSystem = 0x1e57bd8, GetGrass = 0x148e620;
        constexpr std::uintptr_t GrassEnabled = 0x1491f40;
        constexpr std::uintptr_t Tera_Ready = 0xa58;       /* bit 1 */

        constexpr std::uintptr_t Grid_Count = 0x20008, Grid_Cells = 0x20010, Grid_Grass = 0x22c28, Grid_Origin = 0x22c40;
        constexpr int GridSize = 128;
        constexpr float CellSize = 1.5f;
        constexpr std::uintptr_t Cell_State = 0x8, Cell_Key = 0x18, Cell_Heat = 0x30, Cell_Wet = 0x34;
        constexpr std::uint8_t State_Active = 1, State_Heated = 2, State_Burning = 8, State_Done = 0x30;

        constexpr float         CutRadius = 80.0f;     /* m van Link, bij melden en bij ontvangen */
        /* De plaatsingslader maait steeds opnieuw rond kaartobjecten (main+0x1494cf0, soort 2, straal 10) : dat doet het spel van
           de ander zelf ook. Proef 23-12-2026 : ~10 berichten per seconde terwijl niemand iets deed. */
        constexpr std::uintptr_t LoaderReturn = 0x1494d8c;
        constexpr float         SpotRadius = 0.5f;
        constexpr std::uint64_t SpotFrames = 900;      /* 30 s : dezelfde plek een keer */
        constexpr float         NoFriendlyFire = 3.0f; /* elkaar raken uit : niet onder onze voeten aansteken */
        constexpr std::uint64_t SameFrames = 20;       /* een zwaai roept het spel elk beeld aan */
        constexpr std::uint64_t WindowFrames = 30;
        constexpr int           CutsPerWindow = 20;
        constexpr int           CutsPerFrame = 8;
        constexpr int           ScanEvery = 15;         /* beelden : hoogstens 8 tegels, dus ~16 berichten per seconde */
        constexpr std::uint64_t KnownFrames = 1800;    /* zo lang geldt een cel als gemeld */

        struct Descriptor {
            std::uint32_t m_Kind;
            std::uint32_t m_Pad;
            const float*  m_Pos;
            float         m_Radius;
            float         m_Power;
            std::uint8_t  m_Grass, m_Props, m_LowTrees, m_Unknown, m_Wide;
        };
        static_assert(offsetof(Descriptor, m_Pos) == 0x8 && offsetof(Descriptor, m_Radius) == 0x10
            && offsetof(Descriptor, m_Grass) == 0x18 && offsetof(Descriptor, m_Wide) == 0x1c);

        std::uint64_t s_Frames = 0;
        std::atomic<std::uint64_t> s_Revision { 0 }; /* 0 : niet delen (laden) */
        std::atomic<float> s_Player[3];
        coop::log_budget::Budget s_Logs { 60 }, s_FireLogs { 60 };

        std::uintptr_t Main(std::uintptr_t offset) { return exl::util::modules::GetTargetOffset(offset); }

        /* Het spel roept dit vanaf meer draden aan. */
        std::atomic_flag s_CutLock = ATOMIC_FLAG_INIT;
        /* Niet eindeloos wachten : staat de draad met het slot stil achter de onze, dan hangt het spel. Onwaar : sla over. */
        bool LockCuts() {
            for (int i = 0; i < 2000; i++)
                if (!s_CutLock.test_and_set(std::memory_order_acquire))
                    return true;
            return false;
        }
        Cut s_Recent[24];
        int s_NextRecent = 0;
        Cut s_Sent[128]; /* 0 = leeg (m_Kind) */
        int s_NextSent = 0;
        std::uint64_t s_Window = 0;
        int s_InWindow = 0;

        void Share(const Descriptor& d) {
            const auto revision = s_Revision.load(std::memory_order_acquire);
            /* Soort 4 en verbrand gras zonder kleine bomen komen uit het vuurraster : dat loopt via BRND. */
            if (revision == 0 || d.m_Pos == nullptr || !KindShared(static_cast<int>(d.m_Kind))
                || (d.m_Kind == 1 && d.m_LowTrees == 0) || !(d.m_Radius > 0.0f) || !(d.m_Power > 0.0f))
                return;
            Cut c;
            c.m_Scope.m_StageRevision = revision;
            c.m_Kind = static_cast<int>(d.m_Kind);
            c.m_Flags = (d.m_Grass != 0 ? Flag_Grass : 0) | (d.m_Props != 0 ? Flag_Props : 0) | (d.m_LowTrees != 0 ? Flag_LowTrees : 0)
                | (d.m_Wide != 0 ? Flag_Wide : 0);
            std::memcpy(c.m_Pos, d.m_Pos, sizeof(c.m_Pos));
            c.m_Radius = std::fmin(d.m_Radius, MaxRadius);
            c.m_Power = std::fmin(d.m_Power, MaxPower);
            c.m_Frame = g_GameFrame.load(std::memory_order_relaxed);
            for (const float v : c.m_Pos)
                if (!(std::fabs(v) < 20000.0f))
                    return;
            const float lx = c.m_Pos[0] - s_Player[0].load(std::memory_order_relaxed), lz = c.m_Pos[2] - s_Player[2].load(std::memory_order_relaxed);
            if (!(lx * lx + lz * lz <= CutRadius * CutRadius))
                return;
            if (!LockCuts())
                return;
            bool same = false;
            for (const Cut& r : s_Recent) {
                const float dx = r.m_Pos[0] - c.m_Pos[0], dy = r.m_Pos[1] - c.m_Pos[1], dz = r.m_Pos[2] - c.m_Pos[2];
                same |= r.m_Kind == c.m_Kind && r.m_Flags == c.m_Flags && static_cast<std::int64_t>(c.m_Frame - r.m_Frame) < static_cast<std::int64_t>(SameFrames)
                    && r.m_Scope.m_StageRevision == revision && r.m_Power >= c.m_Power - 0.01f
                    && std::sqrt(dx * dx + dy * dy + dz * dz) + c.m_Radius <= r.m_Radius + 0.4f;
            }
            for (const Cut& r : s_Sent) {
                const float dx = r.m_Pos[0] - c.m_Pos[0], dy = r.m_Pos[1] - c.m_Pos[1], dz = r.m_Pos[2] - c.m_Pos[2];
                same |= r.m_Kind == c.m_Kind && (r.m_Flags & c.m_Flags) == c.m_Flags && r.m_Scope.m_StageRevision == revision
                    && static_cast<std::int64_t>(c.m_Frame - r.m_Frame) < static_cast<std::int64_t>(SpotFrames)
                    && r.m_Power >= c.m_Power - 0.01f && r.m_Radius >= c.m_Radius - 0.1f && dx * dx + dy * dy + dz * dz <= SpotRadius * SpotRadius;
            }
            bool sent = false;
            if (c.m_Frame - s_Window >= WindowFrames) {
                s_Window = c.m_Frame;
                s_InWindow = 0;
            }
            if (!same && s_InWindow < CutsPerWindow) {
                s_InWindow++;
                s_Recent[s_NextRecent] = c;
                s_NextRecent = (s_NextRecent + 1) % 24;
                sent = g_CutOut.Push(c); /* vol : dan maar niet, gras is niet belangrijk genoeg om op te wachten */
                if (sent) {
                    s_Sent[s_NextSent] = c;
                    s_NextSent = (s_NextSent + 1) % 128;
                }
            }
            s_CutLock.clear(std::memory_order_release);
#if defined(COOP_TEST_KIT)
            static coop::log_budget::Budget s_OwnLogs { 60 };
            if (sent && s_OwnLogs.Allow())
                Logging.Log("[botw-coop] gras : hier gemaaid op (%.1f, %.1f, %.1f), straal %.1f, soort %d%s, vlaggen %u, gemeld", static_cast<double>(c.m_Pos[0]),
                    static_cast<double>(c.m_Pos[1]), static_cast<double>(c.m_Pos[2]), static_cast<double>(c.m_Radius), c.m_Kind,
                    c.m_Kind == 1 ? " (slag)" : "", c.m_Flags);
#else
            static_cast<void>(sent);
#endif
        }

        HOOK_DEFINE_TRAMPOLINE(ApplyGrassHook) {
            static bool Callback(std::uintptr_t grass, const Descriptor* d) {
                if (coop::config::g_GrassSync && d != nullptr && reinterpret_cast<std::uintptr_t>(__builtin_return_address(0)) != Main(LoaderReturn))
                    Share(*d);
                return Orig(grass, d);
            }
        };

        /* Cellen die al gemeld of ontvangen zijn. Alleen op de draad van het vuurraster. */
        struct Known {
            std::int32_t  m_Key[2] = {};
            std::uint64_t m_Frame = 0; /* 0 = leeg */
        };
        constexpr int MaxKnown = 2048, Probe = 8;
        Known s_Known[MaxKnown];
        std::uint64_t s_KnownRevision = 0;

        /* Waar : was nog niet bekend. */
        bool Remember(std::int32_t x, std::int32_t z, std::uint64_t now) {
            const std::uint32_t hash = (static_cast<std::uint32_t>(x) * 73856093u) ^ (static_cast<std::uint32_t>(z) * 19349663u);
            Known* use = nullptr;
            for (int i = 0; i < Probe; i++) {
                Known& k = s_Known[(hash + static_cast<std::uint32_t>(i)) % MaxKnown];
                if (k.m_Frame != 0 && now - k.m_Frame < KnownFrames && k.m_Key[0] == x && k.m_Key[1] == z)
                    return false;
                if (use == nullptr || k.m_Frame < use->m_Frame)
                    use = &k;
            }
            *use = Known { { x, z }, now };
            return true;
        }

        /* Waarom een cel van de partner hier wel of niet vlam vat (sessie 23-12-2026 : vijf keer 0 van N). */
        enum Lit : int { Aan, BuitenRaster, BijOnzeVoeten, GeenGras, AlVerbrand, AlHeet, Nat, LitCount };

        Lit Ignite(std::uintptr_t grid, std::int32_t x, std::int32_t z) {
            const auto* origin = reinterpret_cast<const std::int32_t*>(grid + Grid_Origin);
            const std::int32_t key[2] = { x, z }, local[2] = { x - origin[0], z - origin[1] };
            if (local[0] < 0 || local[0] >= GridSize || local[1] < 0 || local[1] >= GridSize)
                return BuitenRaster;
            const float dx = (static_cast<float>(x) + 0.5f) * CellSize - s_Player[0].load(std::memory_order_relaxed);
            const float dz = (static_cast<float>(z) + 0.5f) * CellSize - s_Player[2].load(std::memory_order_relaxed);
            if (!coop::pvp::g_FriendlyFire.load(std::memory_order_relaxed) && dx * dx + dz * dz < NoFriendlyFire * NoFriendlyFire)
                return BijOnzeVoeten;
            reinterpret_cast<void (*)(std::uintptr_t, const std::int32_t*)>(Main(ActivateCell))(grid, local);
            const auto cell = reinterpret_cast<std::uintptr_t (*)(std::uintptr_t, const std::int32_t*)>(Main(FindCell))(grid, key);
            if (cell == 0)
                return GeenGras;
            auto& state = *reinterpret_cast<std::uint8_t*>(cell + Cell_State);
            auto& heat = *reinterpret_cast<float*>(cell + Cell_Heat);
            if ((state & State_Active) == 0)
                return GeenGras;
            if ((state & (State_Done | State_Burning)) != 0)
                return AlVerbrand;
            if (heat >= 1.0f)
                return AlHeet;
            if (*reinterpret_cast<const float*>(cell + Cell_Wet) >= 1.0f)
                return Nat;
            /* Warmte 1 : vanaf hier brandt een cel in het spel zelf. */
            state |= State_Heated;
            heat = 1.0f;
            return Aan;
        }

        void ReadFire(std::uintptr_t grid, std::uint64_t revision, std::uint64_t now) {
            const int count = *reinterpret_cast<const std::int32_t*>(grid + Grid_Count);
            const auto* cells = *reinterpret_cast<const std::uintptr_t* const*>(grid + Grid_Cells);
            Burn tiles[8];
            int used = 0, fresh = 0;
            for (int i = 0; i < count && cells != nullptr; i++) {
                const auto cell = cells[i];
                if (cell == 0 || (*reinterpret_cast<const std::uint8_t*>(cell + Cell_State) & State_Burning) == 0)
                    continue;
                const auto* key = reinterpret_cast<const std::int32_t*>(cell + Cell_Key);
                const std::int32_t tx = key[0] >> 3, tz = key[1] >> 3;
                Burn* t = nullptr;
                for (int k = 0; k < used; k++)
                    if (tiles[k].m_Tile[0] == tx && tiles[k].m_Tile[1] == tz)
                        t = &tiles[k];
                if (t == nullptr && used >= 8)
                    continue; /* de volgende ronde */
                if (!Remember(key[0], key[1], now))
                    continue;
                if (t == nullptr) {
                    t = &tiles[used++];
                    t->m_Scope.m_StageRevision = revision;
                    t->m_Tile[0] = tx;
                    t->m_Tile[1] = tz;
                    t->m_Frame = now;
                }
                const int bit = (key[1] & 7) * 8 + (key[0] & 7);
                t->m_Bits[bit >> 5] |= 1u << (bit & 31);
                fresh++;
            }
            for (int k = 0; k < used; k++)
                g_BurnOut.Push(tiles[k]);
            if (fresh > 0 && s_FireLogs.Allow())
                Logging.Log("[botw-coop] gras : %d cellen vatten hier vlam, gemeld", fresh);
        }

        HOOK_DEFINE_TRAMPOLINE(CalcFireGridHook) {
            static void Callback(std::uintptr_t grid) {
                const auto revision = s_Revision.load(std::memory_order_acquire);
                const auto now = g_GameFrame.load(std::memory_order_relaxed);
                Orig(grid); /* eerst : hij schuift het raster met Link mee */
                const auto grass = *reinterpret_cast<const std::uintptr_t*>(grid + Grid_Grass);
                const bool on = coop::config::g_GrassSync && revision != 0 && grass != 0
                    && reinterpret_cast<bool (*)(std::uintptr_t)>(Main(GrassEnabled))(grass);
                if (on) {
                    if (s_KnownRevision != revision) {
                        s_KnownRevision = revision;
                        for (Known& k : s_Known)
                            k = Known {};
                    }
                    Burn in;
                    int why[LitCount] = {}, asked = 0;
                    while (g_BurnIn.Pop(in)) {
                        if (TooOld(now, in.m_Frame) || in.m_Scope.m_StageRevision != revision)
                            continue; /* nog van voor het laden */
                        for (int bit = 0; bit < 64; bit++)
                            if ((in.m_Bits[bit >> 5] >> (bit & 31) & 1u) != 0) {
                                const std::int32_t x = in.m_Tile[0] * 8 + (bit & 7), z = in.m_Tile[1] * 8 + (bit >> 3);
                                asked++;
                                Remember(x, z, now);
                                why[Ignite(grid, x, z)]++;
                            }
                    }
                    if (asked > 0 && s_FireLogs.Allow())
                        Logging.Log("[botw-coop] gras : brand van de partner, %d van %d cellen hier aangestoken (te ver weg %d, bij onze voeten %d,"
                                    " geen gras %d, brandt of verbrand %d, al heet %d, nat %d)", why[Aan], asked, why[BuitenRaster], why[BijOnzeVoeten],
                            why[GeenGras], why[AlVerbrand], why[AlHeet], why[Nat]);
                }
                else
                    for (Burn old; g_BurnIn.Pop(old);) { }
                static std::uint32_t s_Calls = 0;
                if (on && ++s_Calls % ScanEvery == 0)
                    ReadFire(grid, revision, now);
            }
        };

        void Apply(const Cut& c) {
            const auto tera = *reinterpret_cast<const std::uintptr_t*>(Main(TeraSystem));
            if (tera == 0 || (*reinterpret_cast<const std::uint8_t*>(tera + Tera_Ready) & 2) == 0)
                return;
            const auto grass = reinterpret_cast<std::uintptr_t (*)(std::uintptr_t)>(Main(GetGrass))(tera);
            if (grass == 0)
                return;
            Descriptor d {};
            d.m_Kind = static_cast<std::uint32_t>(c.m_Kind);
            d.m_Pos = c.m_Pos;
            d.m_Radius = c.m_Radius;
            d.m_Power = c.m_Power;
            d.m_Grass = (c.m_Flags & Flag_Grass) != 0;
            d.m_Props = (c.m_Flags & Flag_Props) != 0;
            d.m_LowTrees = (c.m_Flags & Flag_LowTrees) != 0;
            d.m_Wide = (c.m_Flags & Flag_Wide) != 0;
            {
                /* Doet onze wereld dezelfde klap ook zelf (de bom van de partner ontploft hier ook), dan niet terugmelden. */
                Cut known = c;
                known.m_Frame = s_Frames + 40;
                if (LockCuts()) {
                    s_Recent[s_NextRecent] = known;
                    s_NextRecent = (s_NextRecent + 1) % 24;
                    s_CutLock.clear(std::memory_order_release);
                }
            }
            const bool done = ApplyGrassHook::Orig(grass, &d); /* niet door de haak : dit gaat niet terug */
            if (s_Logs.Allow())
                Logging.Log("[botw-coop] gras : partner maait op (%.1f, %.1f, %.1f), straal %.1f, soort %d, vlaggen %u, hier %d",
                    static_cast<double>(c.m_Pos[0]), static_cast<double>(c.m_Pos[1]), static_cast<double>(c.m_Pos[2]),
                    static_cast<double>(c.m_Radius), c.m_Kind, c.m_Flags, done);
        }
    }

    void Install() {
        ApplyGrassHook::InstallAtOffset(ApplyGrass);
        CalcFireGridHook::InstallAtOffset(CalcFireGrid);
    }

    void OnFrame() {
        s_Frames++;
        g_GameFrame.store(s_Frames, std::memory_order_relaxed);
        const auto stage = coop::game::ReadLoadedStage();
        coop::game::PlayerState st;
        const bool ready = coop::config::g_GrassSync && stage.m_Revision != 0 && coop::game::IsWorldReady()
            && coop::game::ReadPlayer(st) && st.m_PlayerActor != 0;
        s_Revision.store(ready ? stage.m_Revision : 0, std::memory_order_release);
        Cut in;
        if (!ready) {
            while (g_CutIn.Pop(in)) { }
            return;
        }
        for (int i = 0; i < 3; i++)
            s_Player[i].store(st.m_Pos[i], std::memory_order_relaxed);
        const auto peerStage = coop::players::WorldScope(stage);
        for (int i = 0; i < CutsPerFrame && g_CutIn.Pop(in); i++) {
            const float dx = in.m_Pos[0] - st.m_Pos[0], dz = in.m_Pos[2] - st.m_Pos[2];
            if (in.m_Scope.Matches(peerStage) && dx * dx + dz * dz <= CutRadius * CutRadius)
                Apply(in);
        }
    }

}
