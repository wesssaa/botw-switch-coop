#include "lib.hpp"
#include <lib/log/logger_mgr.hpp>

#include "anim_state.hpp"
#include "beast_rotate.hpp"
#include "champion_fx.hpp"
#include "cutscene.hpp"
#include "dynsym.hpp"
#include "enemy_life.hpp"
#include "game.hpp"
#include "gear.hpp"
#include "ice.hpp"
#include "key_tips.hpp"
#include "rune_share.hpp"
#include "input_inject.hpp"
#include "net_probe.hpp"
#include "notify.hpp"
#include "menu_give.hpp"
#include "minigame_lock.hpp"
#include "minigame_screen.hpp"
#include "map_arrow.hpp"
#include "partner_ui.hpp"
#include "player_damage.hpp"
#include "revive.hpp"
#include "saves.hpp"
#include "switch_ai.hpp"
#include "shock.hpp"
#include "sky_sync.hpp"
#include "model_calc.hpp"
#include "mouse_input.hpp"
#include "tilt.hpp"
#include "sword_probe.hpp"
#include "trees.hpp"
#include "grass.hpp"
#include "horse_roll.hpp"
#include "vanish.hpp"
#include "warmth.hpp"
#include "warp.hpp"

/*
 * Point d'entree du plugin botw-coop (module subsdk9 charge par le rtld du jeu).
 * exl_main s'execute pendant l'initialisation des modules, avant le code du jeu :
 * on n'y fait que le strict minimum, le reste vit dans un thread dedie.
 */
extern "C" void exl_main(void* x0, void* x1) {
    exl::hook::Initialize();

    Logging.Log("[botw-coop] plugin geladen (build " __DATE__ " " __TIME__ ")");

    /* Identifie la version du jeu ; les acces aux donnees du jeu en dependent. */
    coop::game::Init();

#if defined(COOP_SYMDUMP) || defined(COOP_SYMDUMP_HID)
    /* Outil d'analyse : liste les symboles exportes par les modules (voir dynsym.cpp). */
    coop::dynsym::LogInterestingExports();
#endif

    /* Sauvegardes coop separees : avant que le jeu ouvre ses sauvegardes. */
    if (coop::game::IsSupported())
        coop::saves::Install();

    /* Hooks manette : battement d'image (+ script de test avec -DCOOP_INPUT_SCRIPT). */
    coop::input_inject::Install();

    /* Crochet sur le demarrage des sequences d'animation : adresse de la 1.9.0 seulement. */
    if (coop::game::IsSupported()) {
        coop::anim_state::Install();
        /* Messages dans le bandeau d'information du jeu. */
        coop::notify::Install();
        /* Sauvetage par le partenaire a la mort de Link. */
        coop::revive::Install();
        /* Cinematiques partagees. */
        coop::cutscene::Install();
        /* Inclinaison des Creatures divines partagee. */
        coop::beast_rotate::Install();
#ifdef COOP_REMOTE_PAD
        coop::switch_ai::InstallTest();
#endif
        coop::ice::Install();
        coop::rune_share::Install();
        /* Valrichting van omgehakte bomen. */
        coop::trees::Install();
        coop::sky_sync::Install();
        coop::grass::Install();
        coop::vanish::Install();
        coop::champion_fx::Install();
        coop::shock::Install();
        coop::model_calc::Install();
        coop::gear::Install();
        coop::minigame_lock::Install();
        coop::minigame_screen::Install();
        coop::sword_probe::Install();
        coop::warmth::Install();
        /* Partner in het pauzemenu, bij de minimap en als levensbalk boven zijn Link (partner_hud_ingame=). */
        coop::partner_ui::Install();
        coop::map_arrow::Install();
        /* Voorwerpen geven vanuit het inventarismenu. */
        coop::menu_give::Install();
        /* Uitleg met een plaatje van de controller : de knop of toets van deze speler. */
        coop::key_tips::Install();
        /* Treffer van de partner als echte klap van het spel (schrik/omvallen, leven, onkwetsbaarheidstijd). */
        coop::player_damage::Install();
        coop::enemy_life::Install();
        coop::horse_roll::Install();
        /* Muis : graden in plaats van een stick. */
        coop::mouse_input::Install();
        coop::tilt::Install();
        /* Verre teleport : het laadscherm komt direct bij de partner uit. */
        coop::warp::Install();
    }

    /* Thread reseau + sonde d'etat. */
    coop::net_probe::Start();
}

extern "C" NORETURN void exl_exception_entry() {
    /* Applicable uniquement aux applets/sysmodules (commentaire d'exlaunch). */
    EXL_ABORT("Default exception handler called!");
}
