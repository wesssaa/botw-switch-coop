#pragma once

#include "minigame_archery_rules.hpp"
#include "minigame_posts.hpp"
#include "minigame_rules.hpp"
#include "minigame_tracks.hpp"

/*
 * De banen. De plekken komen uit de hoogtekaart van het spel (Terrain/A/MainField, fout tegenover bekende plekken : 0,1 m) en de
 * objecten op de kaart zijn nagelopen : niets hards binnen 9 m van de middenlijn. In het spel nog niet gezien.
 *
 * We rijden op onze eigen banen (minigame_tracks.hpp, gemaakt door tools/build_courses.py). De banen hieronder, in het landschap, zijn
 * alleen nog voor als de eigen baan van die soort ontbreekt : zie minigame::Offered.
 */
namespace coop::minigame_courses {

    using minigame_rules::Course;
    using minigame_rules::Gate;
    using minigame_rules::Way;

    /* Poorten van de zandrobbenrace, 25 en 43 m breed (ActorInfo). */
    constexpr const char RaceGate[] = "FldObj_CheckPointGate";
    constexpr const char RaceFinish[] = "FldObj_GoalGate";
    /* Vlag van een kamp, 11,5 m hoog, tot 400 m ver te zien. Een dunne paal, en hij staat buiten de poorten : geen hek om op te klappen. */
    constexpr const char EdgeFlag[] = "FldObj_SecretBaseFlag_A_01";

    /* Hebra, vanaf Selmies hut : een natuurlijke geul in de sneeuw (wanden 2 tot 8 m op 13 m van het midden), 725 m, 270 m omlaag. */
    constexpr Gate Surf1[] = {
        { { -3142.3f, 633.7f, -3223.2f }, 12.0f }, { { -3218.5f, 604.1f, -3212.6f }, 12.0f }, { { -3284.2f, 573.2f, -3252.7f }, 12.0f },
        { { -3356.5f, 538.4f, -3284.6f }, 12.0f }, { { -3424.0f, 510.0f, -3330.8f }, 12.0f }, { { -3499.1f, 472.5f, -3335.7f }, 12.0f },
        { { -3576.0f, 442.8f, -3345.7f }, 12.0f }, { { -3654.6f, 425.3f, -3356.8f }, 12.0f }, { { -3726.8f, 405.8f, -3390.4f }, 18.0f },
    };
    /*
     * De halfpipe : de zij-geul ten westen van surf1, 426 m, 161 m omlaag. Uit de hoogtekaart : de bodem is minstens 20 m breed (meestal
     * 26) en beide kanten zijn overal 12 m hoog (meestal 46 m uit elkaar). Dezelfde sneeuw als bij Selmies hut op 90% van de weg.
     */
    constexpr Gate Surf3[] = {
        { { -3546.4f, 379.1f, -3093.7f }, 12.0f }, { { -3530.5f, 361.9f, -3035.1f }, 12.0f }, { { -3556.3f, 336.4f, -2981.6f }, 12.0f },
        { { -3586.9f, 311.3f, -2930.2f }, 12.0f }, { { -3622.7f, 285.7f, -2882.1f }, 12.0f }, { { -3662.7f, 259.0f, -2833.5f }, 12.0f },
        { { -3711.7f, 235.2f, -2800.5f }, 18.0f },
    };

    /*
     * Tanagar-kloof : van de rand (358 m) naar beneden door de kloof, 795 m. Gemeten in oude logboeken : ongeveer 9 m/s vooruit en
     * 2,8 omlaag (0,31 per meter). De poorten zakken 0,37 per meter : zweven haalt ze altijd, wie te hoog zit klapt het doek even dicht.
     * Minstens 45 m van de wanden (hoogtekaart), 30 m van de windmolens.
     */
    constexpr Gate Glide1[] = {
        { { -2880.0f, 328.0f, -1520.0f }, 10.0f }, { { -2850.0f, 299.8f, -1450.0f }, 10.0f }, { { -2875.0f, 270.5f, -1375.0f }, 10.0f },
        { { -2920.0f, 239.7f, -1305.0f }, 10.0f }, { { -2915.0f, 210.1f, -1225.0f }, 10.0f }, { { -2935.0f, 181.4f, -1150.0f }, 10.0f },
        { { -2998.0f, 150.4f, -1095.0f }, 10.0f }, { { -3060.0f, 118.5f, -1035.0f }, 10.0f }, { { -3050.0f, 86.8f, -950.0f }, 10.0f },
        { { -3095.0f, 56.0f, -880.0f }, 14.0f },
    };

    /* De wand onder Selmies hut : 80 m omhoog in twee stukken met een richel ertussen, dan rennen naar haar vlag. Sneeuw, dus geen
       regen die de wand glad maakt. */
    constexpr const char ClimbFlag[] = "FldObj_SecretBaseFlag_A_01";    /* 11,5 m hoog */
    constexpr Gate Climb1[] = {
        { { -3084.0f, 610.3f, -3314.0f }, 6.0f, true }, { { -3078.0f, 633.9f, -3303.0f }, 6.0f }, { { -3061.0f, 645.7f, -3299.0f }, 6.0f },
        { { -3066.0f, 657.3f, -3289.0f }, 6.0f, true }, { { -3076.0f, 662.8f, -3280.0f }, 6.0f }, { { -3045.0f, 676.6f, -3238.0f }, 12.0f },
    };

    constexpr Course All[] = {
        SurfTrack, GlideTrack, ClimbTrack, BowTrack,
        { "surf1", Way::Slide, { -3047.0f, 676.3f, -3217.5f }, -1.57f, Surf1, 9, 30.0f, 45.0f, 360000, RaceGate, RaceFinish, 0.5f, 12, 1000.0f,
          { EdgeFlag, 15.0f, 24.0f, 0.0f, Surf1Posts, sizeof(Surf1Posts) / sizeof(Surf1Posts[0]) } },
        { "surf3", Way::Slide, { -3543.0f, 396.3f, -3150.0f }, -0.06f, Surf3, 7, 30.0f, 45.0f, 360000, RaceGate, RaceFinish, 0.5f, 12, 1000.0f,
          { EdgeFlag, 15.0f, 24.0f, 0.0f, Surf3Posts, sizeof(Surf3Posts) / sizeof(Surf3Posts[0]) } },
        { "glide1", Way::Fly, { -2934.0f, 359.4f, -1563.0f }, 0.90f, Glide1, 10, 18.0f, 45.0f, 360000, RaceGate, RaceFinish, -6.0f, 12, 3000.0f },
        { "climb1", Way::Climb, { -3090.0f, 584.1f, -3332.0f }, 0.32f, Climb1, 6, 14.0f, 35.0f, 360000, ClimbFlag, RaceGate, -0.5f, 12, 1000.0f },
        { minigame_archery::GameId, Way::Shoot, { minigame_archery::Stand[0], 140.9f, minigame_archery::Stand[2] }, minigame_archery::StandYaw,
          nullptr, 0, 0.0f, 8.0f, minigame_archery::PlayMs, "", "", 0.0f, 12, 1000.0f },
    };
    constexpr int Count = static_cast<int>(sizeof(All) / sizeof(All[0]));

}
