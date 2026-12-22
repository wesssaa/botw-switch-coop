#pragma once

#include <atomic>
#include <cstdint>

/*
 * Elkaar raken (demande de l'utilisateur, 2026-12-20). Le personnage du partenaire n'a pas de physique : le jeu ne
 * voit donc pas les coups qui le touchent. Ce module les reconnait chez celui qui frappe, avec les valeurs du jeu
 * (botw-coop/combat-stats.txt, lues dans la RomFS du joueur par tools/build_combat_stats.py) :
 *
 * - coup d'arme (sequences Cut* du joueur, anim_state) : partenaire a portee de l'arme equipee (epee 2,2 m, grande
 *   epee 2,7 m, lance 3,3 m), devant Link (tout autour pour l'attaque tournoyante) ; puissance de l'arme + bonus
 *   d'attaque, x2 pour l'attaque tournoyante chargee (CutSF) ;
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
 * Celui qui frappe envoie PVP <genre> <attaque> ; celui qui est touche retire max(1, attaque - defense) quarts de
 * coeur, defense = somme des pieces d'armure portees (comme le jeu : un quart de coeur par point, au moins un).
 * Un coup peut tuer : vie 0, le jeu voit lui-meme la mort a sa controle suivante (fee, Grace de Mipha ou Game Over),
 * et revive.cpp ne releve pas un joueur que le partenaire vient de toucher. Pas de banniere (demande de l'utilisateur).
 *
 * Standaard UIT, en alleen de host kiest (22-12-2026) : de relay stuurt RULE FF 0|1 na WELCOME (--friendly-fire). Uit :
 * geen schade, terugslag of reactie door zwaard, pijl, geworpen wapen, bom of het lichaam van de pop ; ook niet als het
 * spel zelf de klap ziet (player_damage.cpp). Een steen of kist die op iemand valt (soort 4) doet altijd pijn.
 */
namespace coop::pvp {

    enum Kind : std::int32_t { Melee = 1, Arrow = 2, Thrown = 3, Natural = 4 }; /* 3 : geworpen wapen ; 4 : steen, kist, ton */

    /* RULE FF van de relay (netwerkdraad) ; zonder die regel, en na het verbreken : uit. */
    inline std::atomic<bool> g_FriendlyFire { false };

    struct Hit {
        std::int32_t m_Kind = 0;
        std::int32_t m_Amount = 0;  /* attaque avant defense, en quarts de coeur */
        std::int32_t m_From = 0;    /* recu : joueur qui a frappe */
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

    /* Laatste treffer van de partner (clock::NowMs) : revive.cpp redt niet kort na een treffer van de partner. */
    inline std::atomic<std::uint64_t> g_LastHitMs { 0 };

    /* Laatste beeld waarin ZR (boog) ingedrukt was, gezet door de padhook (input_inject.cpp). */
    inline std::atomic<std::uint64_t> g_BowHeldMs { 0 };

    /* Fil du jeu, a chaque image. */
    void OnFrame();

}
