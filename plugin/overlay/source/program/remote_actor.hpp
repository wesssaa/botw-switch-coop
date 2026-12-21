#pragma once

/*
 * Representation du joueur distant dans le monde local : un acteur du jeu, cree
 * a la demande puis deplace a chaque image vers la position recue du reseau.
 *
 * OnFrame() doit etre appele depuis le fil principal du jeu (voir pad_hook).
 */
namespace coop::remote_actor {

    void OnFrame();

    /* Position du personnage du partenaire tel qu'on le voit ici (pieds). Fil du jeu ; false s'il n'est pas en place. */
    bool PuppetPos(float out[3]);

    /* Treffer van ons op de partner (pvp.cpp) : de pop reageert meteen zoals het spel bij Link doet, met de richting
       van de klap (voor/achter/links/rechts, uit de positie van de aanvaller) en de zwaarte 0 licht, 1 middel,
       2 neer (staat na 2 s weer op). Het slachtoffer krijgt zelf geen geraakt-animatie door de mod : zonder dit
       zou de pop bij een echte speler nooit reageren. Elke draad. */
    void PredictHitReaction(int level, const float attacker[3], int windowMs = 0);
    /* windowMs : zo lang de eigen schade-codes van de partner niet nog eens spelen (0 : 1500 ms, zwaar 3500 ms). */

}
