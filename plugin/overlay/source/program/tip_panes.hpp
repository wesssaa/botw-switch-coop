#pragma once

/*
 * De vlakken die het spel in een uitleg laat oplichten, met hun plek en schaal zoals het spel ze neerzet : gelezen uit
 * PaMessageTipsDrcImageNN_00.bflyt (Common.sblarc, BotW 1.9.0) op 27-12-2026. Alleen getallen en namen, gemaakt met een script.
 */
#include <cstdint>

namespace coop::tip_panes {

    /* De cirkel om de knop, de blauwe stip op de knop, de pijlen van een stick, en de pijl van "indrukken". */
    enum class Part : std::uint8_t { Ring, Mark, Arrows, Push };

    /* Plek (y naar boven, het midden van het plaatje is 0, 1.5 beeldpunt per stap) en schaal. */
    struct At {
        float m_X, m_Y, m_ScaleX, m_ScaleY;

        constexpr bool operator==(const At&) const = default;
    };
    struct Pane {
        std::int8_t m_Frame;
        Part m_Part;
        const char* m_Name;
        At m_At;
    };
    inline constexpr Pane Panes[] = {
        { 0, Part::Mark, "P_ZL_00", { -10.0f, 18.0f, 0.8f, 0.8f } }, { 0, Part::Ring, "P_Color_11", { -9.0f, 17.0f, 0.8f, 0.8f } },
        { 1, Part::Mark, "P_L_00", { -13.0f, -3.0f, 0.8f, 0.8f } }, { 1, Part::Ring, "P_Color_13", { -13.0f, -3.0f, 0.8f, 0.8f } },
        { 2, Part::Mark, "P_ZR_00", { 10.0f, 18.0f, 0.8f, 0.8f } }, { 2, Part::Ring, "P_Color_12", { 9.0f, 17.0f, 0.8f, 0.8f } },
        { 3, Part::Mark, "P_R_00", { 13.0f, -3.0f, 0.8f, 0.8f } }, { 3, Part::Ring, "P_Color_23", { 13.0f, -3.0f, 0.8f, 0.8f } },
        { 4, Part::Ring, "P_Color_01", { 13.5f, 9.5f, 0.8f, 0.8f } }, { 4, Part::Mark, "P_Point_00", { 13.5f, 9.5f, 0.6f, 0.6f } },
        { 5, Part::Ring, "P_Color_15", { -0.5f, -4.0f, 0.8f, 0.8f } }, { 5, Part::Mark, "P_Point_01", { -0.5f, -4.0f, 0.6f, 0.6f } },
        { 6, Part::Ring, "P_Color_25", { -0.5f, 23.0f, 0.8f, 0.8f } }, { 6, Part::Mark, "P_Point_02", { -0.5f, 23.0f, 0.6f, 0.6f } },
        { 7, Part::Ring, "P_Color_26", { -15.0f, 9.5f, 0.8f, 0.8f } }, { 7, Part::Mark, "P_Point_03", { -15.0f, 9.5f, 0.6f, 0.6f } },
        { 8, Part::Ring, "P_Color_00", { -19.0f, 37.2f, 0.8f, 0.8f } }, { 8, Part::Mark, "Nt_ControllerNNPlus_00", { -19.0f, 37.2f, 0.67f, 0.67f } },
        { 9, Part::Ring, "P_Color_02", { 18.5f, 37.2f, 0.8f, 0.8f } }, { 9, Part::Mark, "Nt_ControllerNNMinus_00", { 18.5f, 37.2f, 0.67f, 0.67f } },
        { 10, Part::Mark, "P_Point_16", { 0.5f, -27.5f, 0.6f, 0.6f } }, { 10, Part::Mark, "P_Point_17", { 0.5f, -54.5f, 0.6f, 0.6f } },
        { 10, Part::Mark, "P_Point_18", { -13.5f, -41.0f, 0.6f, 0.6f } }, { 10, Part::Mark, "P_Point_19", { 14.5f, -41.0f, 0.6f, 0.6f } },
        { 11, Part::Mark, "P_Point_08", { 0.5f, -27.5f, 0.6f, 0.6f } }, { 11, Part::Ring, "P_Color_03", { 0.5f, -27.5f, 0.8f, 0.8f } },
        { 12, Part::Ring, "P_Color_20", { 0.5f, -54.5f, 0.8f, 0.8f } }, { 12, Part::Mark, "P_Point_09", { 0.5f, -54.5f, 0.6f, 0.6f } },
        { 13, Part::Ring, "P_Color_21", { -13.5f, -41.0f, 0.8f, 0.8f } }, { 13, Part::Mark, "P_Point_10", { -13.5f, -41.0f, 0.6f, 0.6f } },
        { 14, Part::Ring, "P_Color_27", { 14.5f, -41.0f, 0.8f, 0.8f } }, { 14, Part::Mark, "P_Point_11", { 14.5f, -41.0f, 0.6f, 0.6f } },
        { 15, Part::Mark, "P_Point_12", { 0.5f, -27.5f, 0.6f, 0.6f } }, { 15, Part::Mark, "P_Point_13", { 0.5f, -54.5f, 0.6f, 0.6f } },
        { 16, Part::Mark, "P_Point_14", { -13.5f, -41.0f, 0.6f, 0.6f } }, { 16, Part::Mark, "P_Point_15", { 14.5f, -41.0f, 0.6f, 0.6f } },
        { 17, Part::Arrows, "N_Center_02", { 0.0f, 9.5f, 1.0f, 1.0f } }, { 17, Part::Ring, "P_Color_07", { 0.0f, 9.5f, 0.8f, 0.8f } },
        { 18, Part::Arrows, "N_Center_03", { 0.0f, 9.5f, 1.0f, 1.0f } }, { 18, Part::Ring, "P_Color_04", { 0.0f, 9.5f, 0.8f, 0.8f } },
        { 19, Part::Arrows, "N_Center_04", { 0.0f, 9.5f, 1.0f, 1.0f } }, { 19, Part::Ring, "P_Color_06", { 0.0f, 9.5f, 0.8f, 0.8f } },
        { 20, Part::Arrows, "N_Center_05", { 0.0f, 9.5f, 1.0f, 1.0f } }, { 20, Part::Ring, "P_Color_05", { 0.0f, 9.5f, 0.8f, 0.8f } },
        { 21, Part::Arrows, "N_Center_06", { 0.0f, 9.5f, 1.0f, 1.0f } }, { 21, Part::Ring, "P_Color_24", { 0.0f, 9.5f, 0.8f, 0.8f } },
        { 22, Part::Arrows, "N_Center_01", { 0.0f, 9.5f, 1.0f, 1.0f } }, { 22, Part::Ring, "P_Color_22", { 0.0f, 9.5f, 0.8f, 0.8f } },
        { 23, Part::Mark, "P_Point_06", { 0.0f, 9.5f, 0.6f, 0.6f } }, { 23, Part::Push, "N_ArrowPos_01", { 0.0f, 24.0f, 1.0f, 1.0f } },
        { 24, Part::Arrows, "N_Center_11", { -1.0f, -41.0f, 1.0f, 1.0f } }, { 24, Part::Ring, "P_Color_09", { -1.0f, -41.0f, 0.8f, 0.8f } },
        { 25, Part::Ring, "P_Color_19", { -1.0f, -41.0f, 0.8f, 0.8f } }, { 25, Part::Arrows, "N_Center_10", { -1.0f, -41.0f, 1.0f, 1.0f } },
        { 26, Part::Arrows, "N_Center_09", { -1.0f, -41.0f, 1.0f, 1.0f } }, { 26, Part::Ring, "P_Color_17", { -1.0f, -41.0f, 0.8f, 0.8f } },
        { 27, Part::Arrows, "N_Center_08", { -1.0f, -41.0f, 1.0f, 1.0f } }, { 27, Part::Ring, "P_Color_14", { -1.0f, -41.0f, 0.8f, 0.8f } },
        { 28, Part::Arrows, "N_Center_07", { -1.0f, -41.0f, 1.0f, 1.0f } }, { 28, Part::Ring, "P_Color_08", { -1.0f, -41.0f, 0.8f, 0.8f } },
        { 29, Part::Arrows, "N_Center_00", { -1.0f, -41.0f, 1.0f, 1.0f } }, { 29, Part::Ring, "P_Color_18", { -1.0f, -41.0f, 0.8f, 0.8f } },
        { 30, Part::Mark, "P_Point_07", { -1.0f, -41.0f, 0.6f, 0.6f } }, { 30, Part::Push, "N_ArrowPos_00", { -1.0f, -26.5f, 1.0f, 1.0f } },
        { 31, Part::Ring, "P_Color_16", { 0.0f, 9.5f, 0.8f, 0.8f } }, { 32, Part::Ring, "P_Color_10", { -1.0f, -41.0f, 0.8f, 0.8f } },
    };

}
