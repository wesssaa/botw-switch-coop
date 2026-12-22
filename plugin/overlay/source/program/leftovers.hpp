#pragma once

#include <cstdint>
#include <cstdio>
#include <cstring>

#include "game.hpp"
#include "lib.hpp"
#include <lib/log/logger_mgr.hpp>

/*
 * Model-acteurs van de partner die we loslieten terwijl het spel ze (even) niet in zijn lijst had. Proef 22-12-2026 :
 * de geparkeerde motor ontbrak een beeld na het maken, gold als gewist en bleef daarna voor altijd als spookmotor staan.
 * Alleen spelthread.
 */
namespace coop::leftovers {

    constexpr int MissingFrames = 30;        /* zo lang niet te vinden : dan pas echt weg */
    constexpr int KeepFrames = 1800;         /* zo lang blijven we opletten of hij terugkomt */

    struct Entry {
        std::uintptr_t m_Actor;
        int m_Frames;
        char m_Name[32];
    };
    inline Entry g_Entries[16] = {};

    /* Voor elk nieuw acteur : het adres kan van een oude zijn geweest. */
    inline void Forget(std::uintptr_t actor) {
        for (Entry& e : g_Entries)
            if (e.m_Actor == actor)
                e = Entry {};
    }

    inline void Add(std::uintptr_t actor, const char* name) {
        if (actor == 0)
            return;
        Forget(actor);
        Entry* slot = &g_Entries[0];
        for (Entry& e : g_Entries) {
            if (e.m_Actor == 0) {
                slot = &e;
                break;
            }
            if (e.m_Frames > slot->m_Frames)
                slot = &e;      /* vol : de oudste */
        }
        slot->m_Actor = actor;
        slot->m_Frames = 0;
        std::snprintf(slot->m_Name, sizeof(slot->m_Name), "%s", name);
    }

    /* Elk beeld een keer, ook zonder pop. */
    inline void Tick() {
        for (Entry& e : g_Entries) {
            if (e.m_Actor == 0)
                continue;
            if (coop::game::IsActorListed(e.m_Actor) && std::strcmp(coop::game::GetActorName(e.m_Actor), e.m_Name) == 0
                && coop::game::GetActorState(e.m_Actor) != 3) {
                Logging.Log("[botw-coop] achtergebleven \"%s\" alsnog weggehaald (na %d beelden)", e.m_Name, e.m_Frames);
                coop::game::DeleteActor(e.m_Actor);
                e = Entry {};
            } else if (++e.m_Frames > KeepFrames)
                e = Entry {};
        }
    }

}
