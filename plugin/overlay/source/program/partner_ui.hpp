#pragma once

/*
 * De partner in het spel zelf, met de tekst en balken van het spel (instelling partner_hud_ingame=, standaard 1) :
 *  - pauzemenu : onderaan "Naam · online" / "Naam · offline" (laatst bekende naam ; zonder ooit een partner niets),
 *    in het tekstvak T_CoopPartner_00 (tekst-ID @T_CoopP_00) van PauseMenuInfo_00 ;
 *  - minimap : eronder "120 m NO" in het tekstvak T_CoopDist_00 (@T_CDst_00) van AppMap_00 en AppMapDungeon_00 ; leeg zonder
 *    verse positie van de partner in dezelfde wereld (Snapshot : zelfde stage, jonger dan 3 s) ;
 *  - boven zijn Link : de levensbalk van vijanden (MainScreen3D_00, PaEnemyGauge_00) met zijn harten "7¾/21".
 * De tekstvakken komen uit tools/build_coop_layout.py (Pack/Bootup.pack van de mod) ; zonder dat bestand
 * vindt de plugin ze niet, schrijft hij een logregel en doet hij verder niets.
 * Alles wordt geschreven vanuit de updates van de schermen zelf (hooks hieronder), met vtable- en nulcontroles ;
 * tekstvakken worden elke keer opnieuw gezocht.
 */
namespace coop::partner_ui {

    /* Hooks plaatsen (bij het starten, alleen 1.9.0). */
    void Install();

    /* Elk beeld, draad van het spel : positie van het poppetje van de partner doorgeven aan de levensbalk. */
    void OnFrame();

}
