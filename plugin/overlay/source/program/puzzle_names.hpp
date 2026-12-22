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
    inline bool IsLooseWorldObject(const char* name) {
        if (std::strncmp(name, "Obj_LiftRock", 12) == 0)
            return std::strstr(name, "_Korok_") == nullptr;
        if (std::strncmp(name, "Kibako", 6) == 0)
            return std::strstr(name, "_Contain_") != nullptr;
        return std::strncmp(name, "Obj_BreakBoxIron", 16) == 0 || std::strncmp(name, "Obj_RockBroken", 14) == 0
            || std::strcmp(name, "TBox_Field_Iron") == 0;
    }

    /* Romp van een vlot ; het zeil (Obj_RaftWoodSail_*) is een eigen acteur die aan de romp vastzit. */
    inline bool IsRaft(const char* name) {
        return std::strcmp(name, "Obj_RaftWood_A_S_02") == 0;
    }

    /* Objets mobiles dont la position est partagee comme celle des DgnObj_ / FldObj_ a corps dynamique. */
    inline bool IsExtraMovable(const char* name) {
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
    inline bool IsExtraDestructible(const char* name) {
        static constexpr const char* Names[] = {
            "BlockCrack4x4x4", "KibakoDungeon", "Barrel", "Barrel_CDungeon", "BarrelBomb", "BarrelBomb_Balloon",
        };
        for (const char* n : Names)
            if (std::strcmp(name, n) == 0)
                return true;
        return false;
    }

    /*
     * Verdwijnt alleen als het kapot is (gehakt, verbrand, ontploft), nooit omdat het spel een zaal of deur wisselt : die
     * blijven kapot, ook na het laden (vanish.hpp). Ze hebben geen eigen spelvlag (GameData 1.9.0), behalve Barrel.
     */
    inline bool IsRemembered(const char* name) {
        static constexpr const char* Prefixes[] = {
            "FldObj_HangedLamp", "FldObj_SignboardWood", "FldObj_ScaffoldWood", "FldObj_EnemyLookoutBanana",
            "FldObj_FenceWoodDamage", "FldObj_SheepFence", "DgnObj_BoardWood", "DgnObj_HangedLamp",
        };
        for (const char* p : Prefixes)
            if (std::strncmp(name, p, std::strlen(p)) == 0)
                return true;
        return IsExtraDestructible(name);
    }

}
