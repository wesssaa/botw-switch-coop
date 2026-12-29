#pragma once

#include <cstddef>

/*
 * Messages a l'ecran dans le bandeau d'information du jeu (celui de « L'Epee de legende est
 * retournee dans la foret »). Methode d'apres botw-coop (docs/reverse-engineering.md,
 * « On-screen messages »), reverifiee sur notre image de main 1.9.0 (NOTES 5.29) :
 * - main+0xe7a780 (idx) affiche le message idx de LayoutMsg/MainScreen_00 ; idx 0x21 = libelle « 0028 » ;
 * - main+0xe84870 getMessage(fichier, libelle, sortie) : crochet qui, pendant 2 s apres notre
 *   demande, remplace le texte de « 0028 » par le notre. Les autres messages du jeu ne changent pas.
 * Le bandeau tient une courte ligne (~46 caracteres d'apres botw-coop).
 */
namespace coop::notify {

    /* Pose le crochet (au demarrage, version 1.9.0 seulement). */
    void Install();

    /* Texte d'un message du jeu (fichier sans extension, ex. « ActorType/NPC », libelle « Npc_Kakariko005_Name »)
       dans la langue du jeu, en UTF-8. Fil du jeu ; faux tant que getMessage n'a pas ete appele une fois par le
       jeu (vtable des SafeString inconnue) ou si le libelle n'existe pas. */
    bool LookupMessage(const char* file, const char* label, char* out, std::size_t cap, bool preserveLines = false);

    /* Naam van een voorwerp zoals de tas van het spel hem toont, in de taal van het spel (main+0xe84d90). effect :
       CookData::m_Effect van een gerecht, dan staat ook "(kracht)" of "Mighty" erbij. Kent het spel hem niet, dan de
       namenlijst en anders een algemeen woord ; nooit de interne naam. Fil du jeu. Blijft 32 namen lang geldig. */
    const char* ItemName(const char* actor, int effect = -1);
    bool OtherLanguage();

    /* Speldraad : het gewone tekstvenster van het spel met eigen tekst (minigame_signs), buiten een gebeurtenis om ; het gaat na A
       vanzelf dicht. `text` moet blijven bestaan tot het venster dicht is. false : kan nu niet. */
    bool OpenDialogue(const char16_t* text, unsigned length);
    bool IsDialogueOpen();

    /* De banner houdt zoveel tekens ; Post kort langere tekst af met "…". */
    constexpr int BannerChars = 46;

    /* Lecture du curseur de la dernière boîte locale acceptée, sur 1000. */
    int DialogueReveal();

    /* Soort bericht dat later ingetrokken kan worden (Cancel). 0 : gewoon bericht. */
    enum Tag : int {
        TagNone = 0,
        TagTpaIn = 1,     /* teleportvraag van de partner aan ons (tpa.cpp) : voor in de wachtrij, de laatste blijft staan */
        TagTpaOut = 2,    /* onze teleportvraag aan de partner (tpa.cpp) */
        TagGiveOffer = 3, /* aanbod van de partner bij snel geven (transfers.cpp) */
        TagNoPartner = 4, /* « geen partner » (tpa.cpp, warp.cpp) : hooguit een keer per 10 s, wat er ook om vraagt */
        TagHostWait = 6,  /* de host is weg (host_wait.cpp) : blijft staan tot Cancel */
        TagMinigame = 7,  /* alles over een minigame : weg bij een nieuwe ronde, bij weggaan, laden en een open menu */
        TagExtra = 5,     /* wat de partner doet, geen antwoord nodig : alleen in beeld met extra_messages=1 */
    };

    /* Met un message en file (UTF-8, tronque a BannerChars, met "…"). Tout fil. Dezelfde tekst met dezelfde soort die al in
       de wachtrij staat, wordt niet nog eens toegevoegd. */
    void Post(const char* text, int tag = TagNone);

    /* Tout fil : berichten van deze soort die nog niet getoond zijn, gaan uit de wachtrij, en een bericht van deze
       soort wordt niet meer opnieuw getoond (zie OnFrame). Een bericht dat al op het scherm staat, blijft tot het
       vanzelf weggaat (ongeveer 2 s, zie CloseEarly in notify.cpp). */
    void Cancel(int tag);

    /* Fil du jeu : de banner van deze soort staat nu in beeld (TagTpaIn blijft staan tot Cancel of een ander bericht). */
    bool IsShowing(int tag);
    /* Fil du jeu : er staat een banner in beeld, van welke soort ook. */
    bool IsShowingAny();

    /* Fil du jeu : hetzelfde, en hij staat er helemaal (niet meer in beweging). */
    bool IsStanding(int tag);

    /* Tekenaar van het hoofdscherm : een staande banner toont de voortgang van het houden (tpa::HoldText). */
    void UpdateShownText();

    /* Fil du jeu, a chaque image : affiche le message suivant quand le monde est pret. */
    void OnFrame();

}
