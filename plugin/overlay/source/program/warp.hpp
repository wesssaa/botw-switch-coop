#pragma once

#include <cstdint>

/*
 * Teleport naar de andere speler : linker stick 1,5 s ingedrukt houden. Het verzoek blijft staan tot Link er is
 * (wens 22-12-2026 : "gewoon altijd") :
 * - tot 250 m : meteen, op een plek waar de partner zelf net was (nooit in een muur) ;
 * - tot 1100 m een verre sprong, met Link vastgehouden tot de grond geladen is ;
 * - verder : een laadscherm van het spel, dat direct bij de partner uitkomt (geen tussenstop bij een heiligdom, dus ook
 *   niets dat onderweg ontdekt wordt) ;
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

    /* Speldraad (pad) : linkerstick die de mod even stuurt, om mee te vliegen of een wand te grijpen. ownX/ownY : wat de speler
       zelf doet. false : niets doen. */
    bool SteerStick(int ownX, int ownY, int& x, int& y);

    /* Fil du jeu, a chaque image. */
    void OnFrame();

    /* Na de controle van de spelversie : reizen dat direct bij de partner uitkomt (StartPosHook). */
    void Install();

    /* Speldraad : ga naar de partner van nu, en blijf het hooguit `limitMs` proberen. Ook voor de gedeelde filmpjes
       (NOTES 5.61). */
    constexpr std::uint64_t JoinLimitMs = 300000;
    void RequestJoinPartner(std::uint64_t limitMs = JoinLimitMs);
    /* Hetzelfde naar een bepaalde speler, ook als die nu niet onze maat is (de server maakt hem dat dan). */
    void RequestJoin(int peer, std::uint64_t limitMs = JoinLimitMs);
    /* Speldraad : vaste grond waar de partner het laatst stond (hooguit 300 m van waar hij nu is), anders waar hij nu is. */
    bool PartnerGround(float out[3]);
    /* Speldraad : terug naar een plek in de buitenwereld (na een gedeeld filmpje waarvoor Link naar de partner ging). Een
       eigen teleportverzoek of een geladen save gaat voor. */
    void RequestReturn(const float pos[3], const char* why = "terug na filmpje");
    /* Er loopt of wacht een teleport of reis. */
    bool IsBusy();
    /* Link wordt nu verplaatst of vastgehouden (reis, sprong) : geen filmpje starten. */
    bool IsMovingLink();
    /* Fil du jeu : Link pose en (x, y, z), a moins de 250 m, avec les memes controles que la teleportation
       vers le partenaire (corps Havok verifie, ecritures repetees 10 images). false si rien n'est ecrit. */
    bool PlaceAt(float x, float y, float z, const char* why);
    /* Speldraad (minigame.cpp) : met een laadscherm van het spel recht naar een plek in de buitenwereld, hoe ver ook, kijkend naar
       yaw (rad, 0 : +Z). IsBusy() tot hij er is ; waar hij uitkwam zelf nakijken. false : nu niet. */
    bool TravelTo(const float pos[3], float yaw, const char* why);
    /* Speldraad : Link kijkt naar yaw. Alleen zijn eigen matrix, dus vlak na PlaceAt. */
    void Turn(float yaw);
    bool HasGlider();
    /* Speldraad, elk beeld zolang het nodig is : de mod drukt voor de speler op de knop die het zweefdoek opent. */
    void PressGlider();
    /* Speldraad : stopt een eigen teleportverzoek dat nog wacht. */
    void DropRequests(const char* why);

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
    /* Meetsprong (tools/farjump.py) : zoals de verre sprong, maar naar (x, y, z), tot 1200 m, zonder partner en zonder schakelaar. */
    void DebugFarJump(float x, float y, float z);
#endif

}
