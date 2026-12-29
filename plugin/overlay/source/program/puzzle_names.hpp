#pragma once

#include <cstring>

/*
 * Objets d'enigme sans prefixe DgnObj_ / FldObj_ (NOTES 6.30). Releve des cartes des sanctuaires et des Creatures
 * divines (Pack/Dungeon*.pack et Pack/Remains*.pack de la RomFS 1.9.0) : noms d'objets places dont le premier corps
 * de Actor/Physics/<nom>.bphysics a motion_type Dynamic. Ils etaient ignores par le partage des objets mobiles (6.23)
 * et des objets detruits (6.28), qui ne regardaient que les prefixes.
 * Laisses de cote : cordes (Rope, RopeWire, profil Rope), rubis poses (profil Item), engrenages et roues sur axe
 * (SwitchGear*, SpurGearSmall, MagneGear, SwitchWaterWheel_A, Test_SwitchWind), balancoire BalanceLift : leur position
 * est tenue par une liaison, la forcer pourrait lutter contre elle (non essaye).
 */
namespace coop::puzzle_names {

    /*
     * Losse voorwerpen in de open wereld (namen uit ActorInfo.product.sbyml, 1.9.0) : optilbare rotsen, breekbare en
     * gewone kisten, rotsblokken, ijzeren schatkist. Ze worden pas gevolgd nadat ze verplaatst zijn (enemy_life.cpp).
     * Niet de Korok-rotsen : hun puzzel hoort bij elke speler. Van een schatkist wordt alleen de plaats gedeeld,
     * de inhoud blijft per speler.
     */
    constexpr bool IsLooseWorldObject(const char* name) {
        if (std::strncmp(name, "Obj_LiftRock", 12) == 0)
            return std::strstr(name, "_Korok_") == nullptr;
        if (std::strncmp(name, "Kibako", 6) == 0)
            return std::strstr(name, "_Contain_") != nullptr;
        return std::strncmp(name, "Obj_BreakBoxIron", 16) == 0 || std::strncmp(name, "Obj_RockBroken", 14) == 0
            || std::strcmp(name, "TBox_Field_Iron") == 0;
    }

    /*
     * Hendel waar je tegenaan slaat (GoronCannonSwitch.baiprog : gewone SwitchHit). Zijn stand bepaalt alles : de hoek van het
     * Goronkanon (0 of TiltAngle van de kaart), een hek of luchtstroom in Kasteel Hyrule. switch_ai.cpp deelt die stand. Zijn
     * plaats delen we niet : bij het kanon hangt het lichaam eraan vast (FixedCs) en trok de leider het steeds terug.
     */
    constexpr bool IsCannonLever(const char* name) { return std::strcmp(name, "FldObj_GoronCannonSwitch_A_01") == 0; }
    constexpr bool IsLever(const char* name) {
        return IsCannonLever(name) || std::strcmp(name, "TwnObj_HyruleCastleObject_SelectorSwitch_A_01") == 0;
    }

    /* Romp van een vlot ; het zeil (Obj_RaftWoodSail_*) is een eigen acteur die aan de romp vastzit. */
    constexpr bool IsRaft(const char* name) {
        return std::strcmp(name, "Obj_RaftWood_A_S_02") == 0;
    }

    /* Objets mobiles dont la position est partagee comme celle des DgnObj_ / FldObj_ a corps dynamique. */
    constexpr bool IsExtraMovable(const char* name) {
        static constexpr const char* Names[] = {
            "AncientBall", "StoneBall", "IronBall", "RockRollA",
            "KibakoDungeon", "Barrel", "Barrel_CDungeon", "Test_MetalBarrel_A",
            "BarrelBomb", "BarrelBomb_Balloon",
            "ElectricBallGenerator", "ElectricBallNoCarriable", "SwitchElectric0_Dynamic", "ElectricGenerator_Dynamic",
        };
        for (const char* n : Names)
            if (std::strcmp(name, n) == 0)
                return true;
        return std::strncmp(name, "Obj_BoxIron_", 12) == 0 /* caisses de metal (magnetisme) */
            || IsLooseWorldObject(name);
    }

    /* Objets qui peuvent etre detruits (casses, brules, explosifs) : leur disparition est partagee comme celle des
       DgnObj_ / FldObj_. */
    constexpr bool IsExtraDestructible(const char* name) {
        static constexpr const char* Names[] = {
            "BlockCrack4x4x4", "KibakoDungeon", "Barrel", "Barrel_CDungeon", "BarrelBomb", "BarrelBomb_Balloon",
        };
        for (const char* n : Names)
            if (std::strcmp(name, n) == 0)
                return true;
        /* Doornranken, oude tonnen, bomvaten, houten schilden en rotsdeksels in de open wereld : geen eigen spelvlag. */
        static constexpr const char* Prefixes[] = {
            "Obj_Plant_IvyBurn", "Obj_BarrelOld", "BarrelBomb", "Obj_ShieldFenceWood", "Obj_RockCover",
            "Obj_DLC_ShieldFenceSnow", "TwnObj_HyruleCastleObject_Stanchion", "TwnObj_HyruleCastleObject_Wallcrack_Before",
        };
        for (const char* p : Prefixes)
            if (std::strncmp(name, p, std::strlen(p)) == 0)
                return true;
        /* Borden in dorpen ; "Sighboard" staat zo in het spel. */
        return std::strncmp(name, "TwnObj", 6) == 0
            && (std::strstr(name, "ignboard") != nullptr || std::strstr(name, "Sighboard") != nullptr || std::strstr(name, "GuidePost") != nullptr);
    }

    /*
     * Nooit weghalen omdat het bij de ander weg is : wat bij een Korok-puzzel hoort, en de bollen van raadsels en opdrachten
     * (DgnObj_AncientBall_*, FldObj_NakedIslandBall_* ...). Die gaan niet kapot ; valt er een in de afgrond, dan zet elk spel zijn
     * eigen bol terug. Zonder bol is het raadsel niet meer op te lossen. Een ballon (Balloon) kan wel kapot.
     */
    constexpr bool IsPersonal(const char* name) {
        if (std::strstr(name, "Korok") != nullptr)
            return true;
        const char* ball = std::strstr(name, "Ball");
        return ball != nullptr && std::strncmp(ball, "Balloon", 7) != 0;
    }

    /*
     * Hoort bij het eigen verhaal : dit kapotmaken start in dat spel een gesprek of filmpje, of zet een vlag die niet gedeeld wordt
     * (links in de kaart van 1.9.0). Haalden we het weg omdat de ander het brak, dan gebeurde dat hier niet meer.
     */
    constexpr bool IsStoryObject(unsigned hash) {
        constexpr unsigned Hashes[] = {
            0x355bac9cu, /* rots voor Yunobo in de noordgroeve (Demo346_0) */
            0xd0176fcfu, 0x1bc52e27u, 0xa71c6569u, /* rots, steiger en schedelrots daar (Fire_Relic_Storage_*) */
            0x45b02830u, /* doek in de schuilplaats van de Yiga (SDemo_B-6) */
            0x4d52a8c4u, 0x5abd46d1u, /* flessenpost (Bottle_Break) */
        };
        for (const unsigned h : Hashes)
            if (h == hash)
                return true;
        return false;
    }

    /* Vast decor dat ook van verder weg gevolgd wordt (vanish.cpp) : een bompijl reikt ver. Eerst de goedkoopste vergelijking. */
    constexpr bool IsFarDecor(const char* name) {
        return std::strncmp(name, "FldObj_", 7) == 0 || IsExtraDestructible(name);
    }

    /*
     * Struiken, varens en bloemen van de kaart. Er staan er heel veel en ze groeien gewoon terug : wel weg bij de ander, maar niet
     * onthouden. Niet Obj_FlowerWhite_A (het bloemperk van een opdracht : wie erop trapt krijgt straf) en niets van de Koroks.
     */
    constexpr bool IsPlant(const char* name) {
        if (std::strstr(name, "Korok") != nullptr || std::strstr(name, "IvyBurn") != nullptr || std::strcmp(name, "Obj_FlowerWhite_A") == 0)
            return false;
        return std::strncmp(name, "Obj_Plant", 9) == 0 || std::strncmp(name, "Obj_Flower", 10) == 0
            || std::strncmp(name, "Plant_Fern", 10) == 0;
    }

    /* Bomen zonder stronk en stam (ActorInfo 1.9.0) : trees.cpp ziet ze niet omgaan, ze verdwijnen gewoon als ze kapot zijn. */
    constexpr bool IsTreeWithoutStump(const char* name) {
        if (std::strncmp(name, "Obj_Tree", 8) != 0)
            return false;
        static constexpr const char* Parts[] = {
            "Low_", "Mini_", "_LL", "Broadleaf_A_SS", "Broadleaf_B_L", "Ghost_A_01", "Ghost_A_02", "Ghost_A_04", "Burned_A_02",
            "Snowberry", "Cherry", "UmeTree", "Baobab",
        };
        for (const char* p : Parts)
            if (std::strstr(name, p) != nullptr)
                return true;
        return false;
    }

    /*
     * Verdwijnt alleen als het kapot is (gehakt, verbrand, ontploft), nooit omdat het spel een zaal of deur wisselt : die
     * blijven kapot, ook na het laden (vanish.hpp). Ze hebben geen eigen spelvlag (GameData 1.9.0), behalve Barrel.
     */
    constexpr bool IsRemembered(const char* name) {
        static constexpr const char* Prefixes[] = {
            "FldObj_HangedLamp", "FldObj_SignboardWood", "FldObj_ScaffoldWood", "FldObj_EnemyLookoutBanana",
            "FldObj_FenceWoodDamage", "FldObj_SheepFence", "DgnObj_BoardWood", "DgnObj_HangedLamp",
            /* Gebarsten muren in een schrijn : zonder eigen spelvlag, dus na doodgaan of later binnenkomen stonden ze er weer. */
            "DgnObj_WallCrack", "DgnObj_BlockCrack", "DgnObj_PillarCrack",
        };
        for (const char* p : Prefixes)
            if (std::strncmp(name, p, std::strlen(p)) == 0)
                return true;
        return IsExtraDestructible(name);
    }

}
