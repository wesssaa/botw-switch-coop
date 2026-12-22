#pragma once

#include <cstddef>
#include <cstring>

/*
 * Conversations de PNJ (dialogue.cpp) : règles pures, testées sur l'hôte par tools/test_dialogue_rules.cpp.
 *
 * Toute demande d'événement passe par le crochet de cutscene.cpp (main+0x110d1b8), qui lit le nom du
 * flowchart et le point d'entrée. Relevé des journaux d'essai (journaux de jeu de build/runs, 2026-12-08) :
 *  - conversations engagées par le joueur : « Npc_Kakariko001 / Talk », « Find_Impa / Finish_Npc_Kakariko005_Talk »,
 *    « Water_Relic / Step2_Npc_Zora004_Talk », « Find_Impa / Kakariko002_FirstTalk_Front » ;
 *  - remarques de proximité, sans conversation : « Npc_Zora011 / Near », « .../Ready_Npc_Zora036_Near » ;
 *  - souvenirs : « RememberTag / Talk_Demo137_0 » (cinématique, traitée par cutscene.cpp).
 */
namespace coop::dialogue {

    inline constexpr int RevealScale = 1000;
    inline constexpr int RevealUnknown = -1;

    // Le curseur natif compte les unités UTF-16 avant suppression des balises.
    constexpr int RevealPermille(const char16_t* text, std::size_t length, std::size_t cursor) {
        if (cursor > length)
            return RevealUnknown;
        int shown = 0, total = 0;
        for (std::size_t i = 0; i < length && text[i] != 0;) {
            const std::size_t begin = i;
            const char16_t c = text[i++];
            if (c == 0x0e || c == 0x0f) {
                const std::size_t header = c == 0x0e ? 3 : 2;
                if (header > length - i)
                    return RevealUnknown;
                const std::size_t payload = c == 0x0e ? (text[i + 2] + 1u) / 2u : 0;
                if (payload > length - i - header)
                    return RevealUnknown;
                i += header + payload;
                continue;
            }
            if (c < 0x20 && c != '\r' && c != '\n' && c != '\t')
                continue;
            if (c >= 0xd800 && c <= 0xdbff && i < length && text[i] >= 0xdc00 && text[i] <= 0xdfff)
                ++i;
            ++total;
            shown += begin < cursor && i <= cursor;
        }
        return total > 0 ? shown * RevealScale / total : RevealUnknown;
    }

    inline bool EndsWith(const char* text, const char* suffix) {
        const std::size_t n = std::strlen(text), m = std::strlen(suffix);
        return n >= m && std::strcmp(text + n - m, suffix) == 0;
    }

    // IsPlayed_DemoNNN_N est une condition sur le PNJ, pas une demande
    // de lecture de la scène. N'accepter que la forme observée dans Fire_Relic.
    inline bool IsTalkAfterDemo(const char* entry, const char* demo) {
        const char* npc = std::strstr(entry, "Npc_");
        if (!npc || (npc != entry && npc[-1] != '_'))
            return false;
        const char* condition = std::strchr(npc + 4, '_');
        constexpr char prefix[] = "_IsPlayed_";
        if (!condition || condition == npc + 4 || condition >= demo ||
            static_cast<std::size_t>(demo - condition) != sizeof(prefix) - 1 ||
            std::strncmp(condition, prefix, sizeof(prefix) - 1) != 0)
            return false;
        const char* digits = demo + 4;
        if (std::strspn(digits, "0123456789") != 3 || digits[3] != '_')
            return false;
        const char* part = digits + 4;
        return *part >= '0' && *part <= '9' && std::strcmp(part + 1, "_Talk") == 0;
    }

    /*
     * Vrai pour une conversation engagée avec un PNJ. Points d'entrée relevés dans les 497 flowcharts
     * Event/Npc_*.sbeventpack de la RomFS 1.9.0 (flowchart du même nom que le paquet) :
     *  - « Talk » (484 PNJ) et les variantes de quête « ..._Talk », « ...Talk_... » ;
     *  - voyageurs Npc_Road_* : « MSG_<nom>_NN » et « RetMSG_<nom>_NN » (essai talk01 : Kanny,
     *    « Npc_Road_005 / RetMSG_Taba_00 ») ;
     *  - « hello » (37 PNJ) et « ClerkAsk » (29 marchands).
     * Remarques ambiantes exclues : toute entrée contenant « Near » (« Near », « ..._Near »,
     * « NearActorsTalk » entre PNJ, « MeetingNear »).
     */
    inline bool IsConversation(const char* flow, const char* entry) {
        if (flow == nullptr || entry == nullptr || flow[0] == '\0' || entry[0] == '\0')
            return false;
        if (std::strncmp(flow, "Demo", 4) == 0)
            return false;   /* cinématiques et souvenirs : cutscene.cpp */
        if (std::strstr(entry, "Near") != nullptr)
            return false;   /* remarque en passant */
        if (const char* demo = std::strstr(entry, "Demo"))
            return IsTalkAfterDemo(entry, demo);
        return std::strstr(entry, "Talk") != nullptr || std::strncmp(entry, "MSG_", 4) == 0 ||
            std::strncmp(entry, "RetMSG_", 7) == 0 || std::strcmp(entry, "hello") == 0 ||
            std::strcmp(entry, "ClerkAsk") == 0;
    }

    /* Nom d'acteur du PNJ : « Npc_X » trouvé dans le point d'entrée (jusqu'au « _ » suivant), sinon le flowchart
       s'il commence par « Npc_ », sinon le flowchart. */
    template <std::size_t N>
    void NpcLabel(const char* flow, const char* entry, char (&out)[N]) {
        out[0] = '\0';
        const char* npc = entry != nullptr ? std::strstr(entry, "Npc_") : nullptr;
        if (npc != nullptr) {
            const char* end = std::strchr(npc + 4, '_');
            std::size_t len = end != nullptr ? static_cast<std::size_t>(end - npc) : std::strlen(npc);
            if (len >= N)
                len = N - 1;
            std::memcpy(out, npc, len);
            out[len] = '\0';
            return;
        }
        if (flow == nullptr)
            return;
        std::size_t len = std::strlen(flow);
        if (len >= N)
            len = N - 1;
        std::memcpy(out, flow, len);
        out[len] = '\0';
    }

    // Bludo utilise Npc_Goron006 dans le flow de quête Fire_Relic.
    inline bool MatchesDialogueBank(const char* flow, const char* npc, const char* bank) {
        return *flow && (std::strcmp(flow, bank) == 0 ||
            (std::strncmp(npc, "Npc_", 4) == 0 && npc[4] && std::strcmp(npc, bank) == 0));
    }

    /* Réglage dialogue= de botw-coop.txt (écrit par le lanceur). */
    enum class Mode { Individual = 0, Invite = 1, Shared = 2 };

    constexpr bool MessageToken(const char* text) {
        if (*text == '\0')
            return false;
        for (; *text; ++text) {
            const char c = *text;
            if (!((c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z') ||
                (c >= '0' && c <= '9') || c == '_'))
                return false;
        }
        return true;
    }
}
