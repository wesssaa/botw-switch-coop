#include "model_calc.hpp"

#include "bone_follow.hpp"
#include "game.hpp"
#include "players.hpp"

#include "lib.hpp"
#include <lib/log/logger_mgr.hpp>
#include <lib/util/sys/modules.hpp>

#include <atomic>

namespace coop::model_calc {

    namespace {
        constexpr std::uintptr_t CallSite = 0x151fc30, CalcModel = 0x1525f3c;
        constexpr std::uint32_t BranchLink(std::int64_t distance) { return 0x94000000u | (static_cast<std::uint32_t>(distance >> 2) & 0x3ffffffu); }
        static_assert(BranchLink(CalcModel - CallSite) == 0x940018c3u && BranchLink(-4) == 0x97ffffffu);

        /* Tekenen van een acteur (main+0x1523d0c, 1.9.0) : niets als een van deze bits aan staat of zolang de wachttijd loopt.
           Bit 0 slaat ook het doorrekenen over (main+0x151fc24) en stond hier tot 26-12 op elk stuk : daardoor waren de kleren weg. */
        constexpr std::uintptr_t Actor_Flags = 0x518, Actor_DrawDelay = 0x4f8;
        constexpr std::uint32_t Flags_NotDrawn = 0x10021;

        /* Reekslijst van een acteur -> menger die elk beeld alle botten kan zetten (main+0x10caeac) ; uit als +0x20 nul is. */
        constexpr std::uintptr_t Actor_Sequences = 0x560, Sequences_Blender = 0xb0, Blender_Enabled = 0x20, BlenderVtable = 0x1d1e2e0;

        constexpr float FitLimit = 0.5f;        /* m, stuk en lijf in hetzelfde beeld doorgerekend */
        constexpr float FitLimitLate = 3.0f;    /* m, aanroep niet verlegd : een beeld verschil */
        constexpr int   MisfitFrames = 10;      /* zo lang fout voor de huid weer verschijnt */

        constexpr int MissedFrames = 3;   /* zo lang rekent het spel het lijf niet door (buiten beeld) : dan de stukken zelf */
        constexpr int Turns = 90;         /* zo vaak zonder nieuwe Follow : een pop die oplost krijgt er even geen */

        std::uintptr_t s_Base = 0;
        bool s_Installed = false;

        struct Pop {
            std::atomic<std::uintptr_t> m_Body { 0 };
            std::atomic<int>  m_Turns { 0 };
            std::atomic<int>  m_Calls { 0 };
            std::atomic<bool> m_Running { false };
            std::atomic<bool> m_Own { false };       /* de stukken worden door het spel zelf doorgerekend */
            std::atomic<std::uintptr_t> m_Pieces[Pieces] {};    /* deze slaat Calc over : Dress doet ze */
            bone_follow::Map  m_Maps[Pieces];
            std::uint32_t m_FitId[Pieces] {};       /* acteur waarvoor het oordeel geldt */
            bool m_Fits[Pieces] {};
            int  m_Misfits[Pieces] {};
            int  m_Missed = 0;
            int  m_Logs = 0, m_FitLogs = 0;
            unsigned long m_Collisions = 0;
        };
        Pop s_Pops[coop::players::Max];

        void Dress(Pop& pop) {
            pop.m_Running.store(true);
            if (pop.m_Turns.load() > 0) {
                pop.m_Turns.fetch_sub(1);
                pop.m_Calls.fetch_add(1);
                if (!pop.m_Own.load())
                    for (const auto& map : pop.m_Maps)
                        if (map.Valid()) {
                            map.Copy(true);
                            reinterpret_cast<RunFn>(s_Base + CalcModel)(map.m_Piece);
                        }
            }
            pop.m_Running.store(false);
        }

        void Run(std::uintptr_t actor) {
            reinterpret_cast<RunFn>(s_Base + CalcModel)(actor);
            for (Pop& pop : s_Pops)
                if (actor != 0 && pop.m_Body.load(std::memory_order_relaxed) == actor)
                    Dress(pop);
        }

        /* Aan de beurt van het stuk zelf : overslaan, het lijf doet het (anders twee threads aan een model). */
        bool DoneByBody(std::uintptr_t actor) {
            for (const Pop& pop : s_Pops)
                for (const auto& piece : pop.m_Pieces)
                    if (actor != 0 && piece.load(std::memory_order_relaxed) == actor)
                        return pop.m_Turns.load() > 0 && !pop.m_Own.load();
            return false;
        }

        void Calc(std::uintptr_t actor) {
            if (DoneByBody(actor))
                return;
            if (g_Watch != nullptr)
                g_Watch(actor, Run);
            else
                Run(actor);
        }

        /* De menger van een stuk zonder skeletreeks zou de botten van het lijf door de ruststand vervangen. */
        void StopBlender(std::uintptr_t piece) {
            const auto sequences = bone_follow::Read<std::uintptr_t>(piece + Actor_Sequences);
            const auto blender = sequences != 0 ? bone_follow::Read<std::uintptr_t>(sequences + Sequences_Blender) : 0;
            if (blender != 0 && bone_follow::Read<std::uintptr_t>(blender) == s_Base + BlenderVtable)
                *reinterpret_cast<volatile std::uint8_t*>(blender + Blender_Enabled) = 0;
        }

        /* Het vorige beeld nakijken. */
        void Judge(int number, Pop& pop, int s) {
            const auto& map = pop.m_Maps[s];
            if (pop.m_FitId[s] != map.m_PieceId) {
                pop.m_FitId[s] = map.m_PieceId;
                pop.m_Fits[s] = false;
                pop.m_Misfits[s] = 0;
                return; /* pas net gekoppeld, nog niet doorgerekend */
            }
            if (s_Installed && (pop.m_Own.load() || pop.m_Missed != 0))
                return; /* buiten beeld */
            const auto flags = bone_follow::Read<std::uint32_t>(map.m_Piece + Actor_Flags);
            const float delay = bone_follow::Read<float>(map.m_Piece + Actor_DrawDelay);
            const bool drawn = (flags & Flags_NotDrawn) == 0 && !(delay > 0.0f);
            bone_follow::Map::Place at;
            const bool near = map.Fits(s_Installed ? FitLimit : FitLimitLate, at), good = drawn && near;
            pop.m_Misfits[s] = good ? 0 : pop.m_Misfits[s] + 1;
            const bool changed = good ? !pop.m_Fits[s] : pop.m_Misfits[s] == MisfitFrames;
            if (!changed)
                return;
            pop.m_Fits[s] = good;
            if (pop.m_FitLogs++ < 40)
                Logging.Log("[botw-coop] kleding volgt (pop %d) : stuk %d %s : bot \"%s\" van het stuk op %.2f %.2f %.2f, van het lijf op %.2f %.2f %.2f (vlaggen %08x, wachttijd %.1f)",
                    number, s, good ? "GOED" : !drawn ? "WORDT NIET GETEKEND, huid blijft zichtbaar" : "STAAT NIET BIJ HET LIJF, huid blijft zichtbaar", at.m_Bone,
                    at.m_Piece[0], at.m_Piece[1], at.m_Piece[2], at.m_Body[0], at.m_Body[1], at.m_Body[2], flags, delay);
        }
    }

    void Install() {
        s_Base = exl::util::GetMainModuleInfo().m_Total.m_Start;
        const auto site = s_Base + CallSite;
        const auto distance = static_cast<std::int64_t>(reinterpret_cast<std::uintptr_t>(&Calc)) - static_cast<std::int64_t>(site);
        if (*reinterpret_cast<const std::uint32_t*>(site) != BranchLink(CalcModel - CallSite) || distance >= 0x8000000 || distance < -0x8000000) {
            Logging.Log("[botw-coop] doorrekenen : aanroep niet verlegd (afstand %ld)", static_cast<long>(distance));
            return;
        }
        exl::patch::CodePatcher patcher(CallSite);
        patcher.Write<std::uint32_t>(BranchLink(distance));
        s_Installed = true;
        Logging.Log("[botw-coop] doorrekenen : aanroep verlegd");
    }

    bool Installed() { return s_Installed; }

    bool Fits(int number, int slot, std::uintptr_t piece) {
        const Pop& pop = s_Pops[number - 1];
        return pop.m_Fits[slot] && pop.m_Maps[slot].m_Piece == piece && pop.m_Maps[slot].m_PieceId == pop.m_FitId[slot];
    }

    void Follow(int number, std::uintptr_t body, const std::uintptr_t (&pieces)[Pieces]) {
        Pop& pop = s_Pops[number - 1];
        pop.m_Turns.store(0);
        if (pop.m_Running.load()) { /* rekent het spel nu, dan niets aanraken */
            pop.m_Turns.store(Turns);
            if (pop.m_Collisions++ < 5)
                Logging.Log("[botw-coop] kleding volgt (pop %d) : het spel is nog aan het rekenen (keer %lu)", number, pop.m_Collisions);
            return;
        }
        pop.m_Missed = pop.m_Calls.exchange(0) != 0 || pop.m_Body.load() != body ? 0 : pop.m_Missed + 1;
        const bool own = !s_Installed || pop.m_Missed >= MissedFrames;
        if (own != pop.m_Own.load() && pop.m_Logs < 20) {
            pop.m_Logs++;
            Logging.Log("[botw-coop] kleding volgt (pop %d) : %s", number, own ? "het lijf wordt nu niet doorgerekend, de stukken rekenen zelf" : "weer samen met het lijf");
        }
        pop.m_Own.store(own);
        pop.m_Body.store(body);
        const bool ready = coop::game::ModelsOf(body) != 0;
        for (int s = 0; s < Pieces; s++) {
            auto& map = pop.m_Maps[s];
            if (!ready || pieces[s] == 0 || coop::game::ModelsOf(pieces[s]) == 0) {
                map.m_Count = 0;
                pop.m_Pieces[s].store(0);
                continue;
            }
            if (!map.For(body, pieces[s])) {
                const bool ok = map.Build(body, pieces[s]);
                if (pop.m_Logs < 20) {
                    pop.m_Logs++;
                    Logging.Log("[botw-coop] kleding volgt (pop %d) : stuk %d, %d botten van het lijf en %d eigen%s", number, s, map.m_Count, map.m_Own,
                        ok ? "" : " : NIET GEKOPPELD");
                }
                if (!ok)
                    map.m_Count = 0;
            }
            pop.m_Pieces[s].store(map.Valid() ? pieces[s] : 0);
            if (!map.Valid())
                continue;
            StopBlender(pieces[s]);
            Judge(number, pop, s);
            if (own)
                map.Copy(false);
        }
        pop.m_Turns.store(Turns);
    }

    void Stop(int number) {
        Pop& pop = s_Pops[number - 1];
        pop.m_Turns.store(0);
        pop.m_Body.store(0);
        pop.m_Calls.store(0);
        pop.m_Own.store(false);
        pop.m_Missed = 0;
        for (auto& piece : pop.m_Pieces)
            piece.store(0);
        if (!pop.m_Running.load())
            for (auto& map : pop.m_Maps)
                map.m_Count = 0;
    }

}
