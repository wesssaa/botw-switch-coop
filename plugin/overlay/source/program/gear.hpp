#pragma once

#include <atomic>
#include <cstdint>

/*
 * Armure portee, montree sur le personnage du partenaire.
 *
 * Joueur local : les pieces portees sont des acteurs Armor_<id>_Head / _Head_B / _Upper /
 * _Lower poses sur Link (d'apres botw-coop, reverse-engineering.md, « Worn armor » ; a
 * reverifier ici). On les repere dans la liste des acteurs, a moins de 0,5 m de Link, et on
 * publie le CRC32 de leur nom (0 = rien) ; le fil reseau les envoie : GEAR <tete> <torse> <jambes>.
 *
 * Partenaire : pour chaque piece annoncee, l'acteur CoopGear_<modele> (genere depuis la RomFS
 * de l'utilisateur, tools/build_puppet.py, table content:/botw-coop/gear-map.bin) est cree,
 * pose chaque image sur la matrice du pantin et joue la meme sequence que lui.
 */
namespace coop::gear {

    /* Meer ruimte voor de gegevens van acteurs die het spel al eens laadde. Bij het laden van de plugin, voor het spel begint. */
    void Install();

    constexpr int Slots = 3; /* 0 tete, 1 torse, 2 jambes */

    /* Ecrits par le fil du jeu (pieces du joueur local), lus par le fil reseau. */
    inline std::atomic<std::uint32_t> g_Local[Slots] = {};
    /* Ecrits par le fil reseau (message GEAR du partenaire), lus par le fil du jeu. */
    inline std::atomic<std::uint32_t> g_Remote[Slots] = {};

    /* Releve des pieces portees par le joueur local. Fil du jeu, chaque image. */
    void OnFrameLocal();

    /*
     * Pieces du partenaire, posees sur le pantin. Fil du jeu, chaque image ou le pantin est vivant.
     * sequence : celle que joue le pantin ; restart : vrai si elle vient d'etre (re)lancee.
     * Renvoie vrai si une piece vient d'etre reveillee : l'appelant relance alors la sequence du
     * pantin pour que corps et armure repartent ensemble. Het oude pak blijft staan tot alle nieuwe
     * stukken hun houding hebben ; dan ruilt alles in hetzelfde beeld.
     */
    bool OnFramePuppet(std::uintptr_t puppet, const float mtx[12], const char* sequence, bool restart, const char* joinWith);

    /* Elk beeld dat er geen pop staat. load : zijn lijf ligt klaar, dus laad vast wat hij aan heeft ; de stukken slapen tot hij
       verschijnt. at : onze eigen plek. */
    void Prepare(const float at[3], bool load);
    /* Zo lang na sinceMs (clock::NowMs) wacht een nieuwe pop niet meer op zijn kleren. */
    bool LostPatience(std::uint64_t sinceMs);

    /* Vrai quand il y a une piece visible a chaque place (ou rien a y mettre : abandonnee, inconnue).
       Le pantin reste cache tant que ce n'est pas le cas : sinon le corps apparait ~0,5-1 s
       sans ses vetements apres chaque recreation (cinematique, Links superposes). */
    bool Dressed();

    /* Le pantin disparait (ou le partenaire part) : retire les pieces creees. keep : hij komt vast terug, laat ze even klaarliggen. */
    void RemoveAll(bool deleteActors, bool keep = false);
    /* Alles van de pop zo ver oplossen (warp_look.hpp : 0 gewoon, 1 weg). Speldraad, elk beeld dat het verandert. */
    void SetDissolve(float level);

}
