#pragma once

#include "pvp_rules.hpp"
#include "pvp_swings.hpp"

#include <atomic>
#include <cstdint>

/*
 * Elkaar raken (demande de l'utilisateur, 2026-12-20). Le personnage du partenaire n'a pas de physique : le jeu ne
 * voit donc pas les coups qui le touchent. Ce module les reconnait chez celui qui frappe, avec les valeurs du jeu
 * (botw-coop/combat-stats.txt, lues dans la RomFS du joueur par tools/build_combat_stats.py) :
 *
 * - slag (reeksen Cut* van Link, anim_state) : alleen in de beelden waarin het wapen in het spel ook raakt, binnen zijn bereik en in
 *   de hoek die het doorloopt (pvp_swings.hpp), en niet door een muur ; te paard en op de motor alleen aan de kant van de slag. Kracht
 *   van het wapen + bonus, x2 voor een draaiaanval. Een slag raakt iedereen die erin staat, ieder een keer ;
 * - aanrijden met paard of motor : alleen hard genoeg (RamPower), en daarna even niet meer ;
 * - fleche (acteurs NormalArrow, FireArrow, ...) : trajectoire entre deux images qui traverse le corps du
 *   partenaire ; puissance de l'arc + bonus, +10 pour une fleche elementaire, 50 pour une fleche bombe ;
 * - objet lance, lache ou projete (magnetisme, Stasis, arme jetee) : objet de notre monde qui entre dans le corps
 *   du partenaire a plus de 5 m/s ; degats = vitesse x masse (metal x2, roche x1,5, tonneau / caisse x0,7) ; une
 *   arme jetee fait 2 x sa puissance, comme dans le jeu. Les objets qui suivent la copie de l'autre (enemy_life) ne
 *   comptent pas : leur mouvement vient de son monde.
 *
 * Les bombes de la tablette ne passent pas par ici : la copie de la bombe explose dans le monde de l'autre et le jeu
 * applique lui-meme ses degats (NOTES 6.04, essai bs3).
 *
 * PVPE <element> <zwaarte> gaat vlak voor PVP uit : vuur, ijs of stroom, en hoe hard hij wankelt. Een oudere relay of mod negeert die
 * regel ; dan is er alleen schade. Zo hoeft PVP zelf niet te veranderen.
 *
 * Celui qui frappe envoie PVP <genre> <attaque> ; celui qui est touche retire max(1, attaque - defense) quarts de
 * coeur, defense = somme des pieces d'armure portees (comme le jeu : un quart de coeur par point, au moins un).
 * Un coup peut tuer : vie 0, le jeu voit lui-meme la mort a sa controle suivante (fee, Grace de Mipha ou Game Over),
 * en revive.cpp redt gewoon, ook als de partner de doder is (23-12-2026). Pas de banniere (demande de l'utilisateur).
 * Wanneer een treffer niet telt (laden, menu, liggen, net gered...) staat in pvp_rules.hpp.
 *
 * Standaard UIT, en alleen de host kiest (22-12-2026) : de relay stuurt RULE FF 0|1 na WELCOME (--friendly-fire). Uit :
 * geen schade, terugslag of reactie door zwaard, pijl, geworpen wapen, bom of het lichaam van de pop ; ook niet als het
 * spel zelf de klap ziet (player_damage.cpp). Een steen of kist die op iemand valt (soort 4) doet altijd pijn.
 */
namespace coop::pvp {

    using namespace rules; /* Kind : Melee, Arrow, Thrown, Natural */

    /* RULE FF van de relay (netwerkdraad) ; zonder die regel, en na het verbreken : uit. */
    inline std::atomic<bool> g_FriendlyFire { false };

    struct Hit {
        std::int32_t m_Kind = 0;
        std::int32_t m_Amount = 0;  /* attaque avant defense, en quarts de coeur */
        std::int32_t m_From = 0;    /* recu : joueur qui a frappe */
        std::int32_t m_To = 0;      /* verstuurd : wie er geraakt is */
        std::int32_t m_Level = -1;  /* reactie : 0 licht, 1 middel, 2 neer ; -1 onbekend (oudere mod) : volgt uit de schade */
        std::int32_t m_Element = 0; /* swings::Element */
    };

    class Queue {
    public:
        bool Push(const Hit& c) {
            const auto head = m_Head.load(std::memory_order_relaxed);
            const auto next = (head + 1) % Capacity;
            if (next == m_Tail.load(std::memory_order_acquire))
                return false;
            m_Items[head] = c;
            m_Head.store(next, std::memory_order_release);
            return true;
        }
        bool Pop(Hit& out) {
            const auto tail = m_Tail.load(std::memory_order_relaxed);
            if (tail == m_Head.load(std::memory_order_acquire))
                return false;
            out = m_Items[tail];
            m_Tail.store((tail + 1) % Capacity, std::memory_order_release);
            return true;
        }

    private:
        static constexpr std::uint32_t Capacity = 64;
        Hit m_Items[Capacity];
        std::atomic<std::uint32_t> m_Head { 0 };
        std::atomic<std::uint32_t> m_Tail { 0 };
    };

    inline Queue g_Outgoing; /* fil du jeu -> fil reseau */
    inline Queue g_Incoming; /* fil reseau -> fil du jeu */

    constexpr std::int32_t MaxAmount = 400;

    /* Laatste beeld waarin ZR (boog) ingedrukt was, gezet door de padhook (input_inject.cpp). */
    inline std::atomic<std::uint64_t> g_BowHeldMs { 0 };

    /* Fil du jeu, a chaque image. */
    void OnFrame();

}
