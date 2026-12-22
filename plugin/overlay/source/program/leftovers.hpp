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
 *
 * Het procesnummer (BaseProc::mId, +0x60, zie GetActorState in game.cpp) hoort bij een acteur, het adres niet : bommen en
 * ijspilaren van de speler zelf hebben dezelfde naam als onze kopie en mogen nooit gewist worden.
 */
namespace coop::leftovers {

    constexpr int MissingFrames = 30;        /* zo lang niet te vinden : dan pas echt weg */
    constexpr int KeepFrames = 1800;         /* zo lang blijven we opletten of hij terugkomt */

    struct Entry {
        std::uintptr_t m_Actor;
        std::uint32_t m_Id;
        int m_Frames;
        bool m_Deleted;                      /* verwijdering gevraagd, staat nog even in de lijst */
        char m_Name[64];
    };
    inline Entry g_Entries[16] = {};

    /*
     * Een vers acteur heeft soms een tijd nog niet zijn eigen naam (proef 22-12-2026) : het volgnummer telt. Alleen de naam is
     * genoeg bij onze eigen modellen (Coop...) : een bom of ijspilaar kan ook van de speler zijn.
     */
    inline bool Is(std::uintptr_t actor, std::uint32_t id, const char* name) {
        return actor != 0 && coop::game::IsActorListed(actor)
            && ((id != 0 && coop::game::GetActorId(actor) == id)
                || (std::strncmp(name, "Coop", 4) == 0 && std::strcmp(coop::game::GetActorName(actor), name) == 0));
    }

    enum class Seen { Here, Wait, Gone };

    /* Elk beeld voor een acteur dat we zelf maakten. id en missing beginnen op 0. Wait : niets op het acteur schrijven. */
    inline Seen Check(std::uintptr_t actor, std::uint32_t& id, int& missing, const char* name) {
        if (id == 0 && coop::game::IsActorListed(actor))
            id = coop::game::GetActorId(actor);
        if (Is(actor, id, name)) {
            missing = 0;
            return Seen::Here;
        }
        return ++missing > MissingFrames ? Seen::Gone : Seen::Wait;
    }

    /* Voor elk nieuw acteur : het adres kan van een oude zijn geweest. */
    inline void Forget(std::uintptr_t actor) {
        for (Entry& e : g_Entries)
            if (e.m_Actor == actor)
                e = Entry {};
    }

    /* id : het nummer uit Check, of 0 als het acteur nog nooit in de lijst stond. */
    inline void Add(std::uintptr_t actor, std::uint32_t id, const char* name) {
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
        slot->m_Id = id != 0 ? id : coop::game::CanReadMemory(actor + 0x60, sizeof(id)) ? coop::game::GetActorId(actor) : 0;
        slot->m_Frames = 0;
        slot->m_Deleted = false;
        std::snprintf(slot->m_Name, sizeof(slot->m_Name), "%s", name);
    }

    /* Ook kort na het wissen : zo ziet het zoeken naar eigen bommen en pilaren hem niet als een van de speler. */
    inline bool Has(std::uintptr_t actor) {
        for (const Entry& e : g_Entries)
            if (e.m_Actor != 0 && e.m_Actor == actor)
                return Is(actor, e.m_Id, e.m_Name);
        return false;
    }

    /* Elk beeld een keer, ook zonder pop. */
    inline void Tick() {
        for (Entry& e : g_Entries) {
            if (e.m_Actor == 0)
                continue;
            if (!e.m_Deleted && Is(e.m_Actor, e.m_Id, e.m_Name)
                && coop::game::GetActorState(e.m_Actor) != 3) {
                Logging.Log("[botw-coop] achtergebleven \"%s\" alsnog weggehaald (na %d beelden)", e.m_Name, e.m_Frames);
                coop::game::DeleteActor(e.m_Actor);
                e.m_Deleted = true;
            } else if (++e.m_Frames > KeepFrames)
                e = Entry {};
        }
    }

}
