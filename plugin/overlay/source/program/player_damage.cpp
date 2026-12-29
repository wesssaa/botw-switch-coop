#include "player_damage.hpp"

#include "clock.hpp"
#include "game.hpp"
#include "host_wait.hpp"
#include "pvp.hpp"
#include "test_switch.hpp"

#include "lib.hpp"
#include <lib/log/logger_mgr.hpp>

#include <atomic>
#include <cmath>
#include <cstdint>
#include <cstring>

/*
 * Treffer van de partner als echte klap van het spel (1.9.0, alles nagekeken in de disassembly) :
 *
 * - De speler heeft een eigen PlayerDamageManager (ctor main+0xcc4b60, vtable main+0x1cd77d0, grootte 0x2f0,
 *   aangemaakt door main+0xcceb7c en bewaard op actor+0x840).
 * - calc (vtable-plek 22, main+0xcc4ba8) telt de onkwetsbaarheidstijd (+0x2e4) af en springt dan naar
 *   DamageManager::calc main+0xb89c6c. Die maakt eerst alles leeg (main+0xb952a4) en verzamelt dan de klappen
 *   van deze beurt. Wat we NA calc toevoegen, blijft staan tot de volgende calc : precies één keer gelezen door
 *   de AI (PlayerNormal leest +0x54 en kiest 小/中/大ダメージ) en door applyDamage (main+0xcc4c3c, leven eraf).
 * - addDamage van de speler (vtable-plek 47, main+0xcc4fbc) :
 *   bool (DamageManager* this, int evt, int dmg, int f48, int minDmg, int f50, int f54, int f40).
 *   Weigert bij onkwetsbaar (actor +0xcf5) en tijdens de tijd na een klap (+0x2e4 > 0) ; anders de basis
 *   main+0xb95514 : +0x44 += dmg, +0x48 += f48, +0x4c += minDmg, en als f54 groter is dan wat er al staat :
 *   +0x50 = f50, +0x54 = f54, +0x40 = f40, en dan geeft hij true.
 * - Soort 9 (+0x5c) = « doorgegeven klap » (zo schrijft het spel zelf main+0xb8ffac) : dan lezen alle
 *   richting-functies de bewaarde velden +0x90 (plek), +0x9c (richting), +0xa8 (raakrichting), +0xb4 (stoot).
 *   De richting is de reisrichting van de klap (aanvaller -> slachtoffer) ; zonder aanvaller neemt het spel de
 *   negatieve kijkrichting, dus « van voren ».
 *
 * Schild van Daruk (26-12-2026, nagekeken in de disassembly) : +0x1cd4 = ladingen (1 tot 3), +0x1e04 = tijd tot hij weer werkt ;
 * main+0xcd9428 noemt hem alleen actief als die tijd 0 is. main+0xcddf48 haalt een lading weg, met het barsteffect, en start bij de
 * laatste de hersteltijd. De AI roept dat alleen aan bij een klap die hij zelf zag (main+0xcaab64), dus niet bij de onze : in de
 * speltest ving Daruk acht klappen achter elkaar op zonder dat er een lading af ging.
 *
 * Vuur, ijs en stroom (25-12-2026, nagekeken in de disassembly) lopen niet via de reactiecode. De speler heeft daarvoor een eigen
 * object op actor+0x2550 (ctor main+0xcc3eec, vtable main+0x1cd76e0). Vtable-plek 12 (main+0xcc41f4) begint een toestand en plek 13
 * beeindigt hem ; de AI van Link leest de bits op +0x08 en kiest dan zelf 凍る (bevroren) of 痺れる (schok : wapen valt).
 */
namespace coop::player_damage {

    namespace {
        constexpr std::uintptr_t PlayerDmgVtable = 0x1cd77d0;
        constexpr std::uintptr_t PlayerDmgCalc = 0xcc4ba8;   /* vtable-plek 22 */
        constexpr std::uintptr_t PlayerAddDamage = 0xcc4fbc; /* vtable-plek 47 */

        constexpr std::uintptr_t Actor_DamageMgr = 0x840;
        constexpr std::uintptr_t Actor_Mtx = 0x398;

        constexpr std::uintptr_t Dm_Actor = 0x18;
        constexpr std::uintptr_t Dm_Damage = 0x44;
        constexpr std::uintptr_t Dm_Reaction = 0x54;
        constexpr std::uintptr_t Dm_Event = 0x5c;
        constexpr std::uintptr_t Dm_HitPos = 0x90;
        constexpr std::uintptr_t Dm_DamageDir = 0x9c;
        constexpr std::uintptr_t Dm_HitDir = 0xa8;
        constexpr std::uintptr_t Dm_Impulse = 0xb4;
        constexpr std::uintptr_t Dm_Flags = 0x216;
        constexpr std::uintptr_t Dm_Size = 0x2f0;

        constexpr int EventForwarded = 9;

        constexpr std::uintptr_t Actor_Status = 0x2550;
        constexpr std::uintptr_t StatusVtable = 0x1cd76e0, StatusStart = 0xcc41f4;
        constexpr std::uintptr_t St_Running = 0x08; /* bit n : toestand n loopt (2 brandt, 3 bevroren, 4 schok) */
        constexpr std::uintptr_t St_Recent = 0xc0;  /* bit n : net gehad, of bestand (het spel wist hem zelf ; ijs na 5 s) */
        constexpr std::uintptr_t St_Factor = 0xcc;  /* gevoeligheid voor vuur, ijs en stroom ; 0 : bestand door kleding of drankje */
        constexpr std::uintptr_t St_Immune = 0x138; /* bit 0 vuur, 1 ijs, 2 stroom */
        constexpr std::uintptr_t St_Size = 0x14c;
        constexpr std::uintptr_t Daruk_Charges = 0x1cd4, Daruk_Wait = 0x1e04, Daruk_WaitFull = 0x1e08, Daruk_Rate = 0x1e0c;
        constexpr std::uintptr_t DarukUse = 0xcddf48;
        /* Reactiecodes (namen uit main+0xb8e208) : 通常ダメージ 0xf, 中ダメージ 0x11, 大ダメージ 0x15. */
        constexpr int ReactLight = 0xf;
        constexpr int ReactMedium = 0x11;
        constexpr int ReactHeavy = 0x15;
        constexpr int ReactNone = 1;     /* 完全無反応 : bevriezen of een schok is de reactie */

        using AddDamageFn = bool (*)(std::uintptr_t, int, int, int, int, int, int, int);

        std::uintptr_t Base() { return exl::util::GetMainModuleInfo().m_Total.m_Start; }

        /* Klap die wacht op de volgende calc (fil du jeu -> fil van calc). */
        struct Pending {
            bool m_Valid = false;
            std::uintptr_t m_Dm = 0;
            std::uintptr_t m_Actor = 0;
            std::uintptr_t m_LifePtr = 0;
            int m_Damage = 0;
            int m_Reaction = 0;
            int m_Kind = 0;
            int m_Element = 0;
            std::uint64_t m_Ms = 0;
            float m_Pos[3] = { 0, 0, 0 };
            float m_Dir[3] = { 0, 0, 0 };
        };

        /* Na een aangenomen klap : bij de volgende calc nakijken of het spel het leven echt verlaagd heeft. */
        struct Check {
            bool m_Valid = false;
            std::uintptr_t m_Dm = 0;
            std::uintptr_t m_Actor = 0;
            std::uintptr_t m_LifePtr = 0;
            int m_LifeBefore = 0;
            int m_Damage = 0;
        };

        /* Daruk ving onze klap op : haalde het spel er een lading voor weg ? */
        struct Charge {
            int m_Calcs = 0;     /* zoveel beurten krijgt het spel nog ; 0 = niets na te kijken */
            std::uintptr_t m_Actor = 0;
            int m_Before = 0;
        };

        /* Zo lang mag de haak zwijgen (trage beelden) voor we zeggen dat het spel stilstaat. */
        constexpr std::uint64_t RunningMs = 500;

        std::atomic<bool> s_Lock { false };
        Pending s_Pending;
        Check s_Check;
        Charge s_Charge;

        std::atomic<bool> s_Installed { false };
        std::atomic<std::uintptr_t> s_LastDm { 0 };
        std::atomic<std::uint64_t> s_LastCalcMs { 0 };
        std::atomic<bool> s_HookSeen { false };
        std::atomic<std::uint32_t> s_Logs { 0 };

        struct Guard {
            Guard() {
                while (s_Lock.exchange(true, std::memory_order_acquire)) {
                }
            }
            ~Guard() { s_Lock.store(false, std::memory_order_release); }
        };

        bool LogAllowed() {
            const auto n = s_Logs.fetch_add(1, std::memory_order_relaxed) + 1;
            return n <= 80 || n % 50 == 0;
        }

        template <typename T>
        T& Field(std::uintptr_t dm, std::uintptr_t off) {
            return *reinterpret_cast<T*>(dm + off);
        }

        void RunCheck(std::uintptr_t dm) {
            if (!s_Check.m_Valid || s_Check.m_Dm != dm)
                return;
            s_Check.m_Valid = false;
            /* De DamageManager is net door het spel gebruikt, dus zijn actor leeft nog : alleen schrijven als het
               nog dezelfde speler is. */
            if (Field<std::uintptr_t>(dm, Dm_Actor) != s_Check.m_Actor)
                return;
            int& life = Field<int>(s_Check.m_LifePtr, 0);
#ifdef COOP_TEST_KIT
            Logging.Log("[botw-coop] test : leven na de klap %d -> %d", s_Check.m_LifeBefore, life);
#endif
            if (life != s_Check.m_LifeBefore || life <= 0)
                return;
            const int after = life - s_Check.m_Damage < 0 ? 0 : life - s_Check.m_Damage;
            life = after;
            if (LogAllowed())
                Logging.Log("[botw-coop] geraakt-reactie : spel trok geen leven af (applyDamage overgeslagen), zelf geschreven %d -> %d",
                    s_Check.m_LifeBefore, after);
        }

        void RunCharge(std::uintptr_t dm) {
            if (s_Charge.m_Calcs == 0)
                return;
            const std::uintptr_t actor = Field<std::uintptr_t>(dm, Dm_Actor);
            const int charges = actor == s_Charge.m_Actor ? Field<int>(actor, Daruk_Charges) : -1;
            if (charges != s_Charge.m_Before || Field<float>(actor, Daruk_Wait) > 0.0f) {
                s_Charge.m_Calcs = 0; /* het spel deed het zelf, of een andere wereld */
                return;
            }
            if (--s_Charge.m_Calcs > 0)
                return;
            reinterpret_cast<void (*)(std::uintptr_t)>(Base() + DarukUse)(actor);
            if (LogAllowed())
                Logging.Log("[botw-coop] geraakt-reactie : schild van Daruk, lading %d -> %d%s", charges, charges - 1, charges == 1 ? " (laadt weer op)" : "");
        }

        /* Kan onze Link nu vlam vatten (1), bevriezen (2) of een schok krijgen (3) ? Zelfde vragen als het spel (main+0xb8818c). */
        bool CanStart(std::uintptr_t actor, int element) {
            const std::uintptr_t st = actor + Actor_Status;
            if (element < 1 || element > 3 || !coop::game::CanReadMemory(st, St_Size) || Field<std::uintptr_t>(st, 0) != Base() + StatusVtable)
                return false;
            const int bit = 1 << (element + 1);
            return (Field<std::uint16_t>(st, St_Running) & bit) == 0 && (Field<std::uint16_t>(st, St_Recent) & bit) == 0
                && Field<float>(st, St_Factor + (element - 1) * 4) > 0.0f && (Field<std::uint8_t>(st, St_Immune) >> (element - 1) & 1) == 0;
        }

        void Start(std::uintptr_t actor, int element) {
            const std::uintptr_t st = actor + Actor_Status;
            reinterpret_cast<void (*)(std::uintptr_t, int)>(Base() + StatusStart)(st, element + 1);
            constexpr const char* Names[] = { "vuur", "ijs", "stroom" };
            if (LogAllowed())
                Logging.Log("[botw-coop] geraakt-reactie : %s %s", Names[element - 1],
                    (Field<std::uint16_t>(st, St_Running) >> (element + 1) & 1) != 0 ? "begonnen" : "niet begonnen");
        }

        void Inject(std::uintptr_t dm) {
            if (!s_Pending.m_Valid)
                return;
            const Pending p = s_Pending;
            s_Pending.m_Valid = false;
            if (p.m_Dm != dm || Field<std::uintptr_t>(dm, Dm_Actor) != p.m_Actor) {
                if (LogAllowed())
                    Logging.Log("[botw-coop] geraakt-reactie : klap vervallen (speler is veranderd), %d kwart niet toegepast", p.m_Damage);
                return;
            }
            /* Klap van de partner van net voor een menu : niet alsnog raken als het menu dichtgaat. */
            if (p.m_Kind != coop::pvp::Natural && coop::clock::NowMs() - p.m_Ms > RunningMs) {
                if (LogAllowed())
                    Logging.Log("[botw-coop] geraakt-reactie : klap vervallen (spel stond stil), %d kwart niet toegepast", p.m_Damage);
                return;
            }
            const int damageBefore = Field<int>(dm, Dm_Damage);
            const int reactBefore = Field<int>(dm, Dm_Reaction);
            const int lifeBefore = Field<int>(p.m_LifePtr, 0);
            const bool start = p.m_Element != 0 && lifeBefore > p.m_Damage && CanStart(p.m_Actor, p.m_Element);
            const int reaction = start && p.m_Element != coop::pvp::swings::Fire ? ReactNone : p.m_Reaction;
            /* f48 = zelfde schade (zoals de vijandenklappen), minDmg 0, f50 0 = NSword (kan altijd schade nemen,
               main+0xb95d54) en kiest de gewone terugduw-tabel, f40 0 = geen bijzondere soort (vuur, elektriciteit…). */
            const bool lead = reinterpret_cast<AddDamageFn>(Base() + PlayerAddDamage)(dm, EventForwarded, p.m_Damage, p.m_Damage, 0, 0,
                reaction, 0);
            const int damageAfter = Field<int>(dm, Dm_Damage);
            const bool accepted = damageAfter != damageBefore;
            if (lead) {
                Field<int>(dm, Dm_Event) = EventForwarded;
                for (int i = 0; i < 3; i++) {
                    Field<float>(dm, Dm_HitPos + i * 4) = p.m_Pos[i];
                    Field<float>(dm, Dm_DamageDir + i * 4) = p.m_Dir[i];
                    Field<float>(dm, Dm_HitDir + i * 4) = p.m_Dir[i];
                    Field<float>(dm, Dm_Impulse + i * 4) = 0.0f;
                }
                Field<std::uint16_t>(dm, Dm_Flags) |= 2;
            }
            if (lead && !accepted && p.m_Damage > 0 && s_Charge.m_Calcs == 0) {
                const int charges = Field<int>(p.m_Actor, Daruk_Charges);
                if (charges >= 1 && charges <= 3 && Field<float>(p.m_Actor, Daruk_Wait) <= 0.0f)
                    s_Charge = { 3, p.m_Actor, charges };
            }
            if (accepted) {
                s_Check.m_Valid = true;
                s_Check.m_Dm = dm;
                s_Check.m_Actor = p.m_Actor;
                s_Check.m_LifePtr = p.m_LifePtr;
                s_Check.m_LifeBefore = lifeBefore;
                s_Check.m_Damage = damageAfter - damageBefore;
                if (start)
                    Start(p.m_Actor, p.m_Element);
                else if (p.m_Element != 0 && LogAllowed())
                    Logging.Log("[botw-coop] geraakt-reactie : element %d niet (bestand, net gehad of dood)", p.m_Element);
            }
            if (LogAllowed())
                Logging.Log("[botw-coop] geraakt-reactie : %s, soort %d, %d kwart, reactie 0x%x (stond 0x%x)%s, richting %.2f %.2f",
                    accepted ? "aangenomen" : lead && p.m_Damage == 0 ? "omgewaaid, geen schade" : lead ? "opgevangen zonder schade (schild van Daruk)" /* main+0xcc5058 : schade 0, de AI haalt een lading weg */
                        : "afgewezen door het spel (onkwetsbaar of net geraakt)", p.m_Kind, p.m_Damage, reaction,
                    reactBefore, lead ? " -> eigen animatie" : (accepted ? ", zwaardere klap had voorrang" : ""), p.m_Dir[0], p.m_Dir[2]);
        }

        void AfterCalc(std::uintptr_t dm) {
            if (dm == 0 || Field<std::uintptr_t>(dm, 0) != Base() + PlayerDmgVtable)
                return;
            s_LastDm.store(dm, std::memory_order_release);
            s_LastCalcMs.store(coop::clock::NowMs(), std::memory_order_release);
            if (!s_HookSeen.exchange(true, std::memory_order_relaxed))
                Logging.Log("[botw-coop] geraakt-reactie : haak op de schade van de speler werkt (main+0x%lx)", static_cast<unsigned long>(PlayerDmgCalc));
#ifdef COOP_TEST_KIT
            /* Voor Inject : alleen klappen die het spel zelf verzamelde, niet die van de partner. */
            if (const int damage = Field<int>(dm, Dm_Damage); damage > 0)
                g_KitDamage.store(damage, std::memory_order_release);
            static bool s_DarukOff = false;
            const bool noLuck = coop::test_switch::g_NoLuck.load(std::memory_order_acquire);
            if (const auto actor = Field<std::uintptr_t>(dm, Dm_Actor); actor != 0 && (noLuck || s_DarukOff)) {
                Field<float>(actor, Daruk_Wait) = Field<float>(actor, Daruk_WaitFull) = noLuck ? 9000.0f : 0.0f;
                Field<float>(actor, Daruk_Rate) = -1.0f;
                s_DarukOff = noLuck;
            }
#endif
            Guard g;
            RunCheck(dm);
            RunCharge(dm);
            Inject(dm);
            if (const int damage = Field<int>(dm, Dm_Damage); damage > 0 && coop::clock::NowMs() < g_SafeUntilMs.load(std::memory_order_relaxed)) {
                Field<int>(dm, Dm_Damage) = 0;
                Field<int>(dm, Dm_Reaction) = 0;
                s_Check.m_Valid = false;
                if (LogAllowed())
                    Logging.Log("[botw-coop] teleport : %d kwart schade tegengehouden", damage);
            }
        }

        HOOK_DEFINE_TRAMPOLINE(PlayerDmgCalcHook) {
            static void Callback(std::uintptr_t dm) {
                Orig(dm);
                AfterCalc(dm);
            }
        };

        /*
         * bool (DamageManager*, BaseProcLink*), vtable-plek 51 van de speler : "moet ik deze aanvaller negeren ?". Het
         * spel vraagt het voor elke klap van deze beurt twee keer (main+0xb8a810 en main+0xb8a8c0) : voor +0xd8 en voor
         * +0xe8 van de klap (het voorwerp of schot, en van wie het is). Bij true telt die klap helemaal niet : geen
         * schade en geen reactie ; de volgende klap van dezelfde beurt telt gewoon.
         */
        constexpr std::uintptr_t PlayerIgnoreAttacker = 0xcc51dc;

        /* De pop van de partner en alles wat bij hem hoort (Coop* : wapens, kleding, paard, motor), en zijn bom als
           elkaar raken uit staat. */
        bool IsPartnerActor(std::uintptr_t actor) {
            const char* name = coop::game::GetActorName(actor);
            if (name != nullptr && std::strncmp(name, "Coop", 4) == 0)
                return true;
            if (coop::pvp::g_FriendlyFire.load(std::memory_order_relaxed) || name == nullptr || std::strncmp(name, "RemoteBomb", 10) != 0)
                return false;
            for (const auto& bomb : g_PartnerBombs)
                if (bomb.load(std::memory_order_relaxed) == actor)
                    return true;
            return false;
        }

        HOOK_DEFINE_TRAMPOLINE(PlayerIgnoreAttackerHook) {
            static bool Callback(std::uintptr_t dm, std::uintptr_t link) {
                if (Orig(dm, link) || coop::host_wait::Waiting())
                    return true;
                if (link == 0)
                    return false;
                const auto attacker = coop::game::ReadLinkedActor(link);
                if (attacker == 0)
                    return false;
                if (IsPartnerActor(attacker)) {
                    static std::atomic<std::uint64_t> s_PartnerLogMs { 0 };
                    const auto now = coop::clock::NowMs();
                    if (now - s_PartnerLogMs.load(std::memory_order_relaxed) > 1000 && LogAllowed()) {
                        s_PartnerLogMs.store(now, std::memory_order_relaxed);
                        Logging.Log("[botw-coop] elkaar raken : klap van %s van de partner genegeerd", coop::game::GetActorName(attacker));
                    }
                    return true;
                }
                for (const auto& harmless : g_Harmless)
                    if (harmless.load(std::memory_order_relaxed) == attacker) {
                        static std::atomic<std::uint64_t> s_LogMs { 0 };
                        static std::atomic<std::uint32_t> s_IgnoreLogs { 0 };
                        const auto now = coop::clock::NowMs();
                        if (now - s_LogMs.load(std::memory_order_relaxed) > 500 && s_IgnoreLogs.fetch_add(1, std::memory_order_relaxed) < 200) {
                            s_LogMs.store(now, std::memory_order_relaxed);
                            Logging.Log("[botw-coop] vijandklap : %s raakt ons niet, hij is alleen boos op de partner", coop::game::GetActorName(attacker));
                        }
                        return true;
                    }
                return false;
            }
        };

        int ReactionFor(int damage, int kind, int level) {
            if (level >= 0)
                return level == 0 ? ReactLight : level == 1 ? ReactMedium : ReactHeavy;
            /* Een oudere mod zegt niet hoe zwaar de zwaai was : afgeleid uit de schade (kwarten hart). */
            if (kind == 2) /* pijl */
                return damage >= 20 ? ReactMedium : ReactLight;
            if (damage >= 20)
                return ReactHeavy;
            if (damage >= 8 || kind >= 3) /* voorwerp : altijd minstens middel */
                return ReactMedium;
            return ReactLight;
        }
    }

    void Install() {
        PlayerDmgCalcHook::InstallAtOffset(PlayerDmgCalc);
        PlayerIgnoreAttackerHook::InstallAtOffset(PlayerIgnoreAttacker);
        s_Installed.store(true, std::memory_order_release);
    }

    bool Running() {
        const std::uint64_t last = s_LastCalcMs.load(std::memory_order_acquire), now = coop::clock::NowMs();
        return last != 0 && (now <= last || now - last < RunningMs);
    }

    bool ApplyReaction(int damage, int kind, const float attacker[3], int level, int element) {
        if (!s_Installed.load(std::memory_order_acquire) || damage <= 0)
            return false;
        coop::game::PlayerState st;
        if (!coop::game::ReadPlayer(st) || st.m_PlayerActor == 0)
            return false;
        const auto actor = st.m_PlayerActor;
        if (!coop::game::CanReadMemory(actor + Actor_DamageMgr, sizeof(std::uintptr_t)))
            return false;
        const auto dm = *reinterpret_cast<const std::uintptr_t*>(actor + Actor_DamageMgr);
        if (dm == 0 || !coop::game::CanReadMemory(dm, Dm_Size))
            return false;
        if (Field<std::uintptr_t>(dm, 0) != Base() + PlayerDmgVtable || Field<std::uintptr_t>(dm, Dm_Actor) != actor)
            return false;
        /* Haak moet deze DamageManager onlangs gezien hebben, anders blijft de klap liggen. */
        const std::uint64_t now = coop::clock::NowMs();
        const std::uint64_t last = s_LastCalcMs.load(std::memory_order_acquire);
        if (s_LastDm.load(std::memory_order_acquire) != dm || last == 0 || now - last > 1000) {
            if (LogAllowed())
                Logging.Log("[botw-coop] geraakt-reactie : haak niet actief voor deze speler (laatst %llu ms geleden), leven direct",
                    static_cast<unsigned long long>(last == 0 ? 0 : now - last));
            return false;
        }
        int life = -1, maxLife = -1;
        std::uintptr_t lifePtr = 0;
        if (!coop::game::GetPlayerLife(life, maxLife, lifePtr) || lifePtr == 0)
            return false;

        float mtx[12];
        coop::game::GetActorMtx(actor, mtx);
        /* Richting van de klap = aanvaller -> slachtoffer, plat. Zonder aanvaller : van voren (min kijkrichting). */
        float dx = -mtx[2], dz = -mtx[10];
        if (attacker != nullptr) {
            const float ax = mtx[3] - attacker[0], az = mtx[11] - attacker[2];
            if (ax * ax + az * az > 1e-4f) {
                dx = ax;
                dz = az;
            }
        }
        float len = std::sqrt(dx * dx + dz * dz);
        if (len < 1e-4f) {
            dx = 0.0f;
            dz = -1.0f;
            len = 1.0f;
        }

        /* Een windvlaag gooit alleen om. */
        const int hurt = element == coop::pvp::swings::Wind ? 0 : damage;

        Guard g;
        if (s_Pending.m_Valid && s_Pending.m_Dm == dm) {
            s_Pending.m_Damage += hurt;
            const int r = ReactionFor(damage, kind, level);
            if (r > s_Pending.m_Reaction)
                s_Pending.m_Reaction = r;
            if (s_Pending.m_Kind == coop::pvp::Natural)
                kind = s_Pending.m_Kind;
        } else {
            s_Pending.m_Damage = hurt;
            s_Pending.m_Reaction = ReactionFor(damage, kind, level);
            s_Pending.m_Element = 0;
        }
        if (element != 0 && element != coop::pvp::swings::Wind)
            s_Pending.m_Element = element;
        s_Pending.m_Valid = true;
        s_Pending.m_Dm = dm;
        s_Pending.m_Actor = actor;
        s_Pending.m_LifePtr = lifePtr;
        s_Pending.m_Kind = kind;
        s_Pending.m_Ms = now;
        s_Pending.m_Pos[0] = mtx[3];
        s_Pending.m_Pos[1] = mtx[7] + 1.0f;
        s_Pending.m_Pos[2] = mtx[11];
        s_Pending.m_Dir[0] = dx / len;
        s_Pending.m_Dir[1] = 0.0f;
        s_Pending.m_Dir[2] = dz / len;
        return true;
    }

}
