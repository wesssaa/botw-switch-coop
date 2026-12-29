#pragma once

#include <cmath>
#include <cstring>

#include "game.hpp"
#include "session.hpp"

/* Regels van de relay die over het lijf van een speler gaan. Ook gebouwd voor de poppen van de derde en vierde speler (pop_copy.hpp). */
namespace coop::pop_lines {

    /*
     * Matrice 3x4 recue du reseau : 12 valeurs finies, rotation bornee a 10 et valeur absolue, position a posLimit. Bornes choisies,
     * larges : le monde fait quelques milliers de metres. Sans ce controle, une valeur infinie ou enorme allait au moteur du jeu
     * (audit Codex 2026-11-16).
     */
    inline bool SaneMtx(const float* m, float posLimit) {
        for (int i = 0; i < 12; i++) {
            const float limit = (i % 4 == 3) ? posLimit : 10.0f;
            if (!std::isfinite(m[i]) || std::fabs(m[i]) > limit)
                return false;
        }
        return true;
    }

    inline bool IsStageKey(const char* stage) {
        if (std::strcmp(stage, "MainField") == 0)
            return true;
        constexpr char StageChars[] = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789_-";
        const std::size_t typeSize = std::strspn(stage, StageChars);
        if (typeSize == 0 || stage[typeSize] != '/')
            return false;
        const char* name = stage + typeSize + 1;
        const std::size_t nameSize = std::strspn(name, StageChars);
        return nameSize != 0 && name[nameSize] == '\0';
    }

    inline coop::session::SpatialScope ScopeFromPeer(int id, const char* receivedStage) {
        const auto stage = coop::game::ReadLoadedStage();
        if (id != coop::session::g_Remote.Id() || (receivedStage != nullptr && std::strcmp(stage.m_Key, receivedStage) != 0))
            return {};
        return coop::session::g_Remote.ScopeInStage(stage);
    }

    /* MTX : waar hij staat en in welke stand. */
    struct Place {
        int      m_Id = 0;
        float    m_Mtx[12];
        unsigned m_Anim = 0;
        char     m_Stage[64] = {};
    };
    bool ReadPlace(const char* line, Place& out);
    void SetPlace(const Place& p, std::uint64_t now);
    /* PT <speler> <ms> : wanneer de MTX die erna komt gold. Waar : het was die regel. */
    bool ReceiveSentAt(const char* line);

    /* GEAR, WPN, VEH, HORS, VPRK, HPRK, HPR2, ACT en KAGO. Waar : het was er een van, ook als hij niet klopte. */
    bool Receive(const char* line, bool live);

    /* Alleen in de kopieen : ook MTX en HP, en alles van deze speler vergeten. */
    bool ReceiveCopy(const char* line, bool live);
    void Forget();

}
