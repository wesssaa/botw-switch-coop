#pragma once

#include <cstdint>

/*
 * Teleport naar de andere speler : linker stick 1,5 s ingedrukt houden. Het verzoek blijft staan tot Link er is
 * (wens 22-12-2026 : "gewoon altijd") :
 * - tot 250 m : meteen, net boven de grond en net achter de partner ;
 * - verder : eerst reizen als een ontdekt reispunt duidelijk dichterbij ligt, de rest vanzelf ;
 * - anders tot 1100 m een verre sprong, met Link vastgehouden tot de grond geladen is (far_jump=0 zet dat uit ; nog
 *   niet gemeten in het spel) ;
 * - kan het even niet, dan wacht het verzoek ("Teleport wacht: ..."). Nog eens lang drukken stopt het.
 * Landt Link niet, dan gaat hij terug naar zijn oude plek ; na een tweede mislukking volgt een melding.
 */
namespace coop::warp {

    /*
     * Fil du jeu, a chaque lecture de manette : recoit les boutons et renvoie ceux que le jeu
     * doit voir. Le clic du stick gauche est retenu tant qu'il est maintenu ; relache en moins
     * de 350 ms, il est rendu au jeu comme un appui court (Link s'accroupit comme d'habitude).
     */
    std::uint64_t FilterPad(std::uint64_t buttons);

    /* Fil du jeu, a chaque image. */
    void OnFrame();

    /* Speldraad : ga naar de partner van nu, en blijf het hooguit `limitMs` proberen. Ook voor de gedeelde filmpjes
       (NOTES 5.61). */
    constexpr std::uint64_t JoinLimitMs = 300000;
    void RequestJoinPartner(std::uint64_t limitMs = JoinLimitMs);
    /* Speldraad : terug naar een plek in de buitenwereld (na een gedeeld filmpje waarvoor Link naar de partner ging). Een
       eigen teleportverzoek of een geladen save gaat voor. */
    void RequestReturn(const float pos[3]);
    /* Er loopt of wacht een teleport of reis. */
    bool IsBusy();
    /* Link wordt nu verplaatst of vastgehouden (reis, sprong) : geen filmpje starten. */
    bool IsMovingLink();
    /* Fil du jeu : Link pose en (x, y, z), a moins de 250 m, avec les memes controles que la teleportation
       vers le partenaire (corps Havok verifie, ecritures repetees 10 images). false si rien n'est ecrit. */
    bool PlaceAt(float x, float y, float z, const char* why);

#ifdef COOP_REMOTE_PAD
    /* Essai seulement : Link souleve de height metres, il retombe (chute mortelle, NOTES 5.37). */
    void DebugLift(float height);
    /* Essai : voyage du jeu vers le point de voyage le plus proche a plus de 300 m. */
    void DebugTravel();
    /* Essai combat : Link pose a `distance` metres du Bokoblin actif le plus proche, de son cote. */
    void DebugApproachEnemy(float distance);
    /* Essai coffre sans ecran : Link pose a 1,6 m du coffre le plus proche, cote +Z (side > 0) ou -Z. */
    void DebugGoToNearestChest(float side);
    /* Essai coffre : Link pose devant le premier coffre de la sauvegarde de test (NOTES 5.8). */
    void DebugGoToFirstChest();
    /* Essai : voyage du jeu vers le point de voyage le plus proche de (x, z). */
    void DebugTravelNear(float x, float z);
    /* Essai : Link pose en (x, y, z), a moins de 250 m. */
    void DebugPlaceAt(float x, float y, float z);
    /* Meetsprong (tools/farjump.py) : zoals far_jump=1, maar naar (x, y, z), tot 1200 m, zonder partner en zonder schakelaar. */
    void DebugFarJump(float x, float y, float z);
#endif

}
