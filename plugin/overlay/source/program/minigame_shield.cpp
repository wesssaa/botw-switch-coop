#include "minigame_shield.hpp"

#include "anim_state.hpp"
#include "config.hpp"
#include "game.hpp"
#include "minigame_shield_rules.hpp"
#include "notify.hpp"

#include "lib.hpp"
#include <lib/log/logger_mgr.hpp>

#include <cstring>

/* Zie minigame_shield.hpp. Nog niet in het spel gezien. */
namespace coop::minigame_shield {

    namespace {
        using coop::config::Tr;

        constexpr int MaxShields = 24;                 /* het spel heeft er hooguit 20 */
        constexpr std::uint64_t CheckMs = 1000, SoonMs = 400;

        Steps s_Steps;
        coop::game::PouchEntry s_Bag[MaxShields];
        std::uint64_t s_Next = 0, s_KeepNext = 0;
        bool s_Ok = false, s_Told = false, s_LateTold = false, s_KeepTold = false;
        int s_LastLife = 0;

        bool IsOurs(const coop::game::PouchEntry& e) {
            return e.m_InInventory && Ours(std::strcmp(e.m_Name, Shield) == 0, e.m_Bonus.m_Flags, e.m_Value);
        }

        void MakeRoom(int n) {
            for (int i = 0; i < n; i++) {
                const auto& e = s_Bag[i];
                if (e.m_Equipped || !e.m_InInventory)
                    continue;
                int before = 0, after = 0;
                const bool ok = coop::game::RemoveInventoryItem(e.m_Name, e.m_Item, before, after);
                Logging.Log("[botw-coop] surfschild : schildentas vol, %s even opzij (komt na de minigame terug) : %s, tas %d -> %d", e.m_Name,
                    ok ? "goed" : "MISLUKT", before, after);
                return;
            }
        }
    }

    void Begin() {
        s_Steps.Reset();
        s_Next = s_KeepNext = 0;
        s_Ok = s_Told = s_LateTold = s_KeepTold = false;
        s_LastLife = 0;
    }

    bool Geared(bool guarded, std::uint64_t waited, std::uint64_t now) {
        const bool worn = !guarded || coop::game::FinishEquip();    /* elk beeld : pas dan heeft Link het echt om, zie game.hpp */
        if (now < s_Next)
            return s_Ok;
        s_Next = now + CheckMs;
        const int n = coop::game::ReadPouch(s_Bag, MaxShields, 1u << 3);
        Look look;
        std::uintptr_t ours = 0, spare = 0;
        for (int i = 0; i < n; i++) {
            const auto& e = s_Bag[i];
            if (IsOurs(e)) {
                look.m_Have = true;
                look.m_Held |= e.m_Equipped && worn;
                ours = e.m_Item;
            } else if (e.m_InInventory) {
                look.m_Other |= e.m_Equipped && worn;
                spare = e.m_Item;
            }
        }
        look.m_Spare = spare != 0;
        look.m_Room = !coop::game::CannotGetItem(Shield, 1);
        look.m_Guarded = guarded;
        look.m_Menu = coop::game::PauseReasons() != 0;
        look.m_Ground = coop::anim_state::Local() == coop::anim_state::Ground;
        look.m_Waited = waited;
        const Act act = n < 0 && waited < LimitMs ? Act::Wait : s_Steps.Next(look, now);   /* tas niet te lezen : niets aan doen */
        s_Ok = act == Act::Ready || act == Act::Late;
        int before = 0, after = 0;
        switch (act) {
            case Act::Clear:
                MakeRoom(n);                           /* de tas is nu anders : straks opnieuw lezen */
                s_Next = now + SoonMs;
                break;
            case Act::Give:
                coop::game::AddInventoryItem(Shield, Life, before, after);
                Logging.Log("[botw-coop] surfschild : %s gegeven, tas %d -> %d", Shield, before, after);
                s_Next = now + SoonMs;
                break;
            case Act::Equip:
            case Act::EquipOther:
                Logging.Log("[botw-coop] surfschild : %s vanzelf om %s", act == Act::Equip ? "het snelle schild" : "ons schild lukt niet, zijn eigen",
                    coop::game::EquipPouchItem(act == Act::Equip ? ours : spare) ? "goed" : "MISLUKT");
                s_Next = now + SoonMs;
                break;
            case Act::Late:
                if (!s_LateTold)
                    Logging.Log("[botw-coop] surfschild : na %lu ms nog niet om, we wachten er niet langer op", waited);
                s_LateTold = true;
                break;
            default: break;
        }
        if (!s_Ok && guarded && !s_Told && !look.m_Menu && waited > SayMs) {
            s_Told = true;
            coop::notify::Post(look.m_Have ? Tr("Open de tas (+): doe het Dageraadschild om", "Open the bag (+): put on the Radiant Shield")
                                           : Tr("Open de tas (+): doe je schild om", "Open the bag (+): put on your shield"),
                coop::notify::TagMinigame);
        }
        return s_Ok;
    }

    void Keep(const float (&player)[3], std::uint64_t now) {
        if (now < s_KeepNext)
            return;
        s_KeepNext = now + CheckMs;
        const int n = coop::game::ReadPouch(s_Bag, MaxShields, 1u << 3);
        int life = 0;
        for (int i = 0; i < n; i++)
            if (std::strcmp(s_Bag[i].m_Name, Shield) == 0 && s_Bag[i].m_Equipped)
                life = s_Bag[i].m_Value;
        /* Alleen als het net minder werd : dan is het schild dat hij draagt weer als nieuw. */
        const bool less = life > 0 && life < Life && life != s_LastLife;
        s_LastLife = life;
        if (!less)
            return;
        struct Find { const float* m_At; int m_Set; } find { player, 0 };
        coop::game::ForEachNamedActor([](const char* name) { return std::strcmp(name, Shield) == 0; },
            [](const coop::game::ActorInfo& info, void* user) {
                auto& f = *static_cast<Find*>(user);
                const float x = info.m_Pos[0] - f.m_At[0], y = info.m_Pos[1] - f.m_At[1], z = info.m_Pos[2] - f.m_At[2];
                f.m_Set += x * x + y * y + z * z < 9.0f && coop::game::SetActorLifeValue(info.m_Actor, Life);
                return false;
            }, &find);
        if (!s_KeepTold)
            Logging.Log("[botw-coop] surfschild : slijtage %d, weer heel gemaakt (%d schild gevonden)", life, find.m_Set);
        s_KeepTold = true;
    }

}
