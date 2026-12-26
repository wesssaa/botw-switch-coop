#include "minigame_bow.hpp"

#include "anim_state.hpp"
#include "config.hpp"
#include "game.hpp"
#include "minigame_bow_rules.hpp"
#include "notify.hpp"
#include "weapons.hpp"

#include "lib.hpp"
#include <lib/log/logger_mgr.hpp>

#include <cstring>

/* Zie minigame_bow.hpp. Nog niet in het spel gezien. */
namespace coop::minigame_bow {

    namespace {
        using coop::config::Tr;

        constexpr std::uint64_t CheckMs = 1000, SoonMs = 300, KeepMs = 200, AgainMs = 1500;
        constexpr int MaxBag = 48;

        Steps s_Steps;
        Shots s_Shots;
        coop::game::PouchEntry s_Bag[MaxBag];
        std::uint64_t s_Next = 0, s_KeepNext = 0, s_AgainAt = 0;
        bool s_Ok = false, s_Told = false, s_LateTold = false, s_BackTold = false, s_WrongTold = false;
        int s_Backs = 0;

        /* Wat de tas zegt. */
        struct Bag {
            int m_Count = 0, m_Arrows = 0;
            std::uintptr_t m_Ours = 0, m_Spare = 0, m_Shaft = 0;
            bool m_Worn = false, m_ShaftReady = false, m_OtherShaft = false;
            const coop::game::PouchEntry* m_Bow = nullptr;     /* de boog die hij volgens de tas draagt */
        };

        Bag Read() {
            Bag b;
            b.m_Count = coop::game::ReadPouch(s_Bag, MaxBag, 1u << 1 | 1u << 2);
            for (int i = 0; i < b.m_Count; i++) {
                const auto& e = s_Bag[i];
                if (!e.m_InInventory)
                    continue;
                if (e.m_Type == 2) {
                    if (std::strcmp(e.m_Name, Arrow) == 0)
                        b.m_Arrows = e.m_Value, b.m_Shaft = e.m_Item, b.m_ShaftReady = e.m_Equipped;
                    else
                        b.m_OtherShaft |= e.m_Equipped;
                    continue;
                }
                if (e.m_Equipped)
                    b.m_Bow = &e;
                if (Ours(e.m_Name, e.m_Bonus.m_Flags, e.m_Value)) {
                    b.m_Ours = e.m_Item;
                    b.m_Worn |= e.m_Equipped;
                } else if (Single(e.m_Name, e.m_Bonus.m_Flags) && (b.m_Spare == 0 || e.m_Equipped))
                    b.m_Spare = e.m_Item;
            }
            return b;
        }

        /* De boog die Link echt draagt, met de bonus die erop zit. De acteur beslist hoeveel pijlen er vliegen, niet de tas. */
        struct Held {
            const char* m_Name = "geen";
            coop::game::WeaponBonus m_Bonus;
            int m_Seen = 0;                            /* twee : hij wisselt net */
            bool m_Single = false;                     /* wat hij draagt schiet een pijl per schot */
            bool m_Ours = false;
        };

        Held Hand() {
            Held h;
            coop::weapons::WornBow bows[2];
            h.m_Seen = coop::weapons::BowsOnLink(bows);
            h.m_Single = h.m_Seen > 0;
            for (int i = h.m_Seen - 1; i >= 0; i--) {
                h.m_Name = bows[i].m_Name;
                if (!coop::game::GetWeaponActorBonus(bows[i].m_Actor, h.m_Bonus))
                    h.m_Bonus = {};
                h.m_Single &= Single(h.m_Name, h.m_Bonus.m_Flags);
            }
            h.m_Ours = h.m_Seen == 1 && std::strcmp(h.m_Name, Bow) == 0 && h.m_Bonus.m_Flags == 0;
            return h;
        }

        /* Liever een boog die er meer tegelijk schiet : wat overblijft kan dan nog dienen als de onze niet lukt. */
        void MakeRoom(int n) {
            int pick = -1;
            for (int i = 0; i < n; i++) {
                const auto& e = s_Bag[i];
                if (e.m_Type != 1 || e.m_Equipped || !e.m_InInventory)
                    continue;
                const bool single = Single(e.m_Name, e.m_Bonus.m_Flags);
                if (pick < 0 || !single)
                    pick = i;
                if (!single)
                    break;
            }
            if (pick < 0)
                return;
            int before = 0, after = 0;
            const bool ok = coop::game::RemoveInventoryItem(s_Bag[pick].m_Name, s_Bag[pick].m_Item, before, after);
            Logging.Log("[botw-coop] boog : bogentas vol, %s even opzij (komt na de minigame terug) : %s, tas %d -> %d", s_Bag[pick].m_Name,
                ok ? "goed" : "MISLUKT", before, after);
        }

        bool Wear(const Bag& b, std::uintptr_t bow) {
            const bool one = bow == 0 || coop::game::EquipPouchItem(bow);
            return (b.m_Shaft == 0 || b.m_ShaftReady || coop::game::EquipPouchItem(b.m_Shaft)) && one;
        }

        /* Een regel per schot : hieraan is te zien welke boog er echt schoot. */
        void TellShots(std::uint64_t now) {
            Shots::Shot shot;
            while (s_Shots.Tell(now, shot)) {
                const Held h = Hand();
                const Bag b = Read();
                Logging.Log("[botw-coop] boog : schot %d, %d pijl(en), %s ; in zijn hand %s (%d gezien, bonus %x/%d), in de tas %s (bonus %x/%d), %d pijlen over",
                    shot.m_Number, shot.m_Arrows, shot.m_Fair ? "telt mee" : "telt NIET", h.m_Name, h.m_Seen,
                    static_cast<unsigned>(h.m_Bonus.m_Flags), h.m_Bonus.m_Value, b.m_Bow != nullptr ? b.m_Bow->m_Name : "geen",
                    b.m_Bow != nullptr ? static_cast<unsigned>(b.m_Bow->m_Bonus.m_Flags) : 0u, b.m_Bow != nullptr ? b.m_Bow->m_Bonus.m_Value : 0, b.m_Arrows);
                if (!shot.m_Fair && !s_WrongTold) {
                    s_WrongTold = true;
                    coop::notify::Post(Tr("Alleen de Sheikah-boog telt", "Only the Royal Guard's Bow counts"), coop::notify::TagMinigame);
                }
            }
        }
    }

    void Begin() {
        s_Steps.Reset();
        s_Shots.Reset();
        s_Next = s_KeepNext = s_AgainAt = 0;
        s_Ok = s_Told = s_LateTold = s_BackTold = s_WrongTold = false;
        s_Backs = 0;
    }

    bool Geared(bool guarded, std::uint64_t waited, std::uint64_t now) {
        if (guarded)
            coop::game::FinishEquip();                 /* elk beeld : zodra de boog gemaakt is, pakt Link hem */
        if (now < s_Next)
            return s_Ok;
        s_Next = now + (s_Ok ? CheckMs : SoonMs);
        Bag b = Read();
        if (b.m_Count < 0 && waited < LimitMs)
            return s_Ok = false;                       /* tas niet te lezen : niets aan doen */
        int before = 0, after = 0;
        if (guarded && coop::game::PauseReasons() == 0 && b.m_Arrows < ArrowsMin) {
            coop::game::AddInventoryItem(Arrow, ArrowsFull - b.m_Arrows, before, after);
            Logging.Log("[botw-coop] boog : pijlen aangevuld, had er %d", b.m_Arrows);
            b = Read();
        }
        const Held hand = Hand();
        Look look;
        look.m_Have = b.m_Ours != 0;
        look.m_Worn = b.m_Worn;
        look.m_InHand = hand.m_Ours;
        look.m_Arrows = b.m_Arrows > 0 && b.m_ShaftReady && !b.m_OtherShaft;
        look.m_Spare = b.m_Spare != 0;
        look.m_SpareWorn = hand.m_Seen == 1 && hand.m_Single && b.m_Bow != nullptr && std::strcmp(b.m_Bow->m_Name, hand.m_Name) == 0;
        look.m_Room = !coop::game::CannotGetItem(Bow, 1);
        look.m_Guarded = guarded;
        look.m_Menu = coop::game::PauseReasons() != 0;
        look.m_Ground = coop::anim_state::Local() == coop::anim_state::Ground;
        look.m_Waited = waited;
        const bool was = s_Ok;
        const Act act = s_Steps.Next(look, now);
        s_Ok = act == Act::Ready || act == Act::Late;
        switch (act) {
            case Act::Clear:
                MakeRoom(b.m_Count);                   /* de tas is nu anders : straks opnieuw lezen */
                break;
            case Act::Give:
                coop::game::AddInventoryItem(Bow, Life, before, after);
                Logging.Log("[botw-coop] boog : %s gegeven, tas %d -> %d", Bow, before, after);
                break;
            case Act::Equip:
            case Act::EquipOther:
                Logging.Log("[botw-coop] boog : %s en gewone pijlen vanzelf gepakt %s, in zijn hand nog %s", act == Act::Equip ? Bow : "eigen boog (een pijl per schot)",
                    Wear(b, act == Act::Equip ? b.m_Ours : b.m_Spare) ? "goed" : "MISLUKT", hand.m_Name);
                break;
            case Act::Ready:
                if (!was)
                    Logging.Log("[botw-coop] boog : klaar, Link heeft %s echt in handen na %lu ms", hand.m_Name, waited);
                break;
            case Act::Late:
                if (!s_LateTold)
                    Logging.Log("[botw-coop] boog : na %lu ms nog niet goed (tas %s, hand %s), we wachten er niet langer op", waited,
                        b.m_Bow != nullptr ? b.m_Bow->m_Name : "geen", hand.m_Name);
                s_LateTold = true;
                break;
            default: break;
        }
        if (!s_Ok && guarded && !s_Told && !look.m_Menu && waited > SayMs) {
            s_Told = true;
            coop::notify::Post(look.m_Have ? Tr("Open de tas (+): Sheikah-boog, gewone pijlen", "Open the bag (+): Royal Guard's Bow and arrows")
                                           : Tr("Maak een plek vrij in je bogentas (+)", "Free up a bow slot in the bag (+)"),
                coop::notify::TagMinigame);
        }
        return s_Ok;
    }

    void Keep(bool guarded, std::uint64_t now) {
        TellShots(now);
        if (!guarded || coop::game::PauseReasons() != 0)
            return;
        coop::game::FinishEquip();
        if (now < s_KeepNext)
            return;
        s_KeepNext = now + KeepMs;
        const Bag b = Read();
        const Held hand = Hand();
        /* Met een eigen boog die een pijl per schot schiet begonnen, omdat de onze niet lukte : dan houdt hij die. */
        const std::uintptr_t want = b.m_Ours != 0 ? b.m_Ours : b.m_Spare;
        const bool bow = b.m_Ours != 0 ? b.m_Worn && (hand.m_Ours || hand.m_Seen != 1) : hand.m_Single;
        const bool shaft = b.m_Shaft == 0 || (b.m_ShaftReady && !b.m_OtherShaft);
        if ((bow && shaft) || now < s_AgainAt)
            return;
        s_AgainAt = now + AgainMs;
        const bool ok = Wear(b, bow ? 0 : want);
        if (s_Backs++ < 20)
            Logging.Log("[botw-coop] boog : gewisseld tijdens de ronde (tas %s, hand %s), terug naar de boog van iedereen : %s", b.m_Bow != nullptr ? b.m_Bow->m_Name : "geen",
                hand.m_Name, ok ? "goed" : "MISLUKT");
        if (!s_BackTold)
            coop::notify::Post(Tr("Iedereen schiet met dezelfde boog en pijlen", "Everyone shoots with the same bow and arrows"), coop::notify::TagMinigame);
        s_BackTold = true;
    }

    void Leave(std::uint64_t at) { s_Shots.Leave(at, Hand().m_Single); }
    bool Counts(std::uint64_t shotMs) { return s_Shots.Fair(shotMs); }

}
