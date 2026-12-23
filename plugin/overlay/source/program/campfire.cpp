#include "campfire.hpp"

#include "config.hpp"
#include "game.hpp"
#include "log_budget.hpp"

#include "lib.hpp"
#include <lib/log/logger_mgr.hpp>

#include <cstring>

/* Zie campfire.hpp. Opzet als ice.cpp. Afstanden en tijden : keuzes, geen metingen. */
namespace coop::campfire {

    namespace {
        constexpr const char*   WoodActor = "FireWoodFromBundle";
        constexpr float         OwnRadius = 40.0f;  /* m : nieuw hout van ons ; verdwijnt het verder weg, dan is het ontladen */
        constexpr float         ShowRadius = 60.0f; /* m : kopie pas maken als onze speler zo dichtbij is */
        constexpr int           ScanEvery = 6;
        constexpr std::uint64_t SettleFrames = 30;  /* hout moet eerst liggen ; ook : kopie pas daarna aansteken */
        constexpr std::uint64_t GoneFrames = 30;    /* zo lang uit de lijst = echt weg (een meting kan een beeld missen) */
        constexpr std::uint64_t ForeignFrames = 1800;
        constexpr float         SameSpot = 1.0f;    /* m : losgelaten kopie van hetzelfde vuur */
        constexpr std::uint64_t StaleFrames = 150;  /* ~5 s niets gehoord */
        constexpr std::uint64_t RequestTimeout = 600;
        constexpr std::uint64_t RetryEvery = 45;
        constexpr int           MaxTries = 3;

        struct Own {
            std::uintptr_t m_Actor = 0;
            std::uint32_t  m_Id = 0;
            std::uint32_t  m_Serial = 0;
            State          m_State = State_Placed;
            float          m_Pos[3] = {};
            std::uint64_t  m_Since = 0;
            std::uint64_t  m_SeenAt = 0;
        };
        Own s_Own[Slots];
        std::uint32_t s_NextSerial = 1;
        int s_NextSlot = 0; /* om de beurt : "weg" van de vorige blijft dan lang genoeg staan om verzonden te worden */

        enum class CopyState { None, Requested, Alive, Dead };
        struct Copy {
            coop::session::SpatialScope m_Scope;
            CopyState      m_State = CopyState::None;
            std::uint32_t  m_Serial = 0;
            std::uintptr_t m_Actor = 0;
            std::uint64_t  m_Since = 0; /* aanvraag, daarna het ontwaken */
            std::uint64_t  m_SeenAt = 0;
            std::uint64_t  m_LastTry = 0;
            int            m_Tries = 0;
            bool           m_Lit = false; /* bij de maker brandend overgenomen */
        };
        Copy s_Copies[Slots];
        coop::game::ActorHandle s_Handles[Slots]; /* het spel schrijft hierin tot de acteur klaar is */
        Fire s_LastRemote[Slots];
        std::uint32_t s_RemoteCount[Slots] = {};
        std::uint64_t s_RemoteAt[Slots] = {};

        /* Elke acteur die wij voor de ander maakten, tot ForeignFrames na de laatste keer dat hij in de lijst stond : nooit
           voor ons eigen hout aanzien. Volgnummer erbij : een adres kan later van een ander stuk hout zijn. */
        struct Foreign {
            std::uintptr_t m_Actor = 0;
            std::uint32_t  m_Id = 0;
            std::uint64_t  m_SeenAt = 0;
            float          m_Pos[3] = {};
        };
        Foreign s_Foreign[32];

        std::uint64_t s_Frames = 0, s_Revision = 0;
        float s_PlayerPos[3] = {};
        coop::log_budget::Budget s_Logs { 60 };

        bool Log() { return s_Logs.Allow(); }

        float Dist2(const float a[3], const float b[3]) {
            const float dx = a[0] - b[0], dy = a[1] - b[1], dz = a[2] - b[2];
            return dx * dx + dy * dy + dz * dz;
        }

        void Remember(std::uintptr_t actor) {
            for (Foreign& f : s_Foreign)
                if (f.m_Actor == actor)
                    f = Foreign {}; /* adres van een vorige */
            Foreign* oldest = &s_Foreign[0];
            for (Foreign& f : s_Foreign) {
                if (f.m_Actor == 0) {
                    oldest = &f;
                    break;
                }
                if (f.m_SeenAt < oldest->m_SeenAt)
                    oldest = &f;
            }
            *oldest = Foreign {};
            oldest->m_Actor = actor;
            oldest->m_SeenAt = s_Frames;
        }

        bool AnyRequested() {
            for (const Copy& c : s_Copies)
                if (c.m_State == CopyState::Requested)
                    return true;
            return false;
        }

        bool InUse(std::uintptr_t actor) {
            for (const Copy& c : s_Copies)
                if (c.m_Actor == actor)
                    return true;
            return false;
        }

        bool OnScan(const coop::game::ActorInfo& info, void*) {
            const std::uint32_t id = coop::game::GetActorId(info.m_Actor);
            for (Foreign& f : s_Foreign)
                if (f.m_Actor == info.m_Actor && (f.m_Id == 0 || id == 0 || f.m_Id == id)) {
                    if (f.m_Id == 0)
                        f.m_Id = id; /* vlak na het maken is er soms nog geen volgnummer (leftovers.hpp) */
                    f.m_SeenAt = s_Frames;
                    std::memcpy(f.m_Pos, info.m_Pos, sizeof(f.m_Pos));
                    return false;
                }
            if (info.m_Name == nullptr || info.m_HashId != 0 || std::strcmp(info.m_Name, WoodActor) != 0
                || coop::game::GetActorState(info.m_Actor) != 1)
                return false;
            Own* own = nullptr;
            for (Own& o : s_Own)
                if (o.m_Actor == info.m_Actor && (o.m_Id == id || id == 0))
                    own = &o;
            if (own == nullptr) {
                /* Kopie in aanmaak : dit kan haar acteur zijn. Echt eigen hout komt er bij een volgende meting bij. */
                if (AnyRequested() || Dist2(info.m_Pos, s_PlayerPos) > OwnRadius * OwnRadius)
                    return false;
                for (int i = 0; i < Slots && own == nullptr; i++) {
                    Own& o = s_Own[(s_NextSlot + i) % Slots];
                    if (o.m_Actor == 0) {
                        own = &o;
                        s_NextSlot = (s_NextSlot + i + 1) % Slots;
                    }
                }
                if (own == nullptr)
                    return false; /* al acht : dit vuur blijft alleen hier */
                *own = Own {};
                own->m_Actor = info.m_Actor;
                own->m_Id = id;
                own->m_Serial = s_NextSerial++;
                own->m_Since = s_Frames;
            }
            own->m_SeenAt = s_Frames;
            std::memcpy(own->m_Pos, info.m_Pos, sizeof(own->m_Pos));
            const int burning = coop::game::GetActorBurning(info.m_Actor);
            if (burning >= 0)
                own->m_State = burning == 1 ? State_Burning : State_Placed;
            return false;
        }

        void ScanLocal() {
            coop::game::ForEachListedActor(OnScan, nullptr);
            for (Foreign& f : s_Foreign)
                if (f.m_Actor != 0 && s_Frames - f.m_SeenAt > ForeignFrames)
                    f = Foreign {};
            for (int s = 0; s < Slots; s++) {
                Own& o = s_Own[s];
                const bool gone = s_Frames - o.m_SeenAt > GoneFrames;
                if (o.m_Actor == 0 || (!gone && (o.m_SeenAt != s_Frames || s_Frames - o.m_Since < SettleFrames)))
                    continue;
                Fire f, before;
                f.m_Scope.m_StageRevision = s_Revision;
                f.m_Serial = o.m_Serial;
                f.m_State = o.m_State;
                std::memcpy(f.m_Pos, o.m_Pos, sizeof(f.m_Pos));
                const bool told = g_Local[s].TryLoad(before) && before.m_Serial == o.m_Serial;
                if (gone) {
                    const bool unloaded = Dist2(o.m_Pos, s_PlayerPos) > OwnRadius * OwnRadius;
                    f.m_State = State_Gone;
                    if (unloaded)
                        f.m_Serial = 0;
                    if (told && Log())
                        Logging.Log("[botw-coop] kampvuur : ons hout nr.%u %s", o.m_Serial, unloaded ? "ontladen, niet meer gemeld" : "is op, gemeld");
                    o = Own {};
                    if (!told)
                        continue;
                } else if ((!told || before.m_State != f.m_State) && Log()) {
                    Logging.Log("[botw-coop] kampvuur : ons hout nr.%u %s op (%.1f, %.1f, %.1f), gemeld", f.m_Serial,
                        f.m_State == State_Burning ? "brandt" : "ligt", static_cast<double>(f.m_Pos[0]),
                        static_cast<double>(f.m_Pos[1]), static_cast<double>(f.m_Pos[2]));
                }
                g_Local[s].Store(f);
            }
        }

        /* Loslaten : de acteur blijft (s_Foreign houdt hem uit onze meldingen), een aanvraag vervalt. */
        void Release(int s) {
            if (s_Copies[s].m_State == CopyState::Requested)
                coop::game::CancelActorRequest(s_Handles[s]);
            s_Copies[s] = Copy {};
        }

        void UpdateFlame(Copy& c, const Fire& want) {
            if (s_Frames - c.m_Since < SettleFrames || coop::game::GetActorState(c.m_Actor) != 1)
                return;
            const int burning = coop::game::GetActorBurning(c.m_Actor);
            if (burning < 0)
                return;
            const bool lit = want.m_State == State_Burning;
            if (lit == c.m_Lit)
                return; /* al overgenomen ; dooft ze hier door regen, dan blijft ze uit */
            if ((burning == 1) == lit || c.m_Tries >= MaxTries) {
                if (Log())
                    Logging.Log("[botw-coop] kampvuur : hout nr.%u van de partner %s%s", c.m_Serial, lit ? "brandt" : "is uit",
                        (burning == 1) == lit ? "" : " NIET GELUKT");
                c.m_Lit = lit;
                c.m_Tries = 0;
                c.m_LastTry = 0;
                return;
            }
            if (c.m_LastTry != 0 && s_Frames - c.m_LastTry < RetryEvery)
                return;
            c.m_LastTry = s_Frames;
            c.m_Tries++;
            coop::game::SetSwitchTorchFire(c.m_Actor, lit);
        }

        void ApplyRemote(int s, const coop::session::SpatialScope& peerStage) {
            Copy& c = s_Copies[s];
            if (Fire fresh; g_Remote[s].TryLoad(fresh))
                s_LastRemote[s] = fresh;
            const Fire want = s_LastRemote[s];
            if (const std::uint32_t count = g_Remote[s].Count(); count != s_RemoteCount[s]) {
                s_RemoteCount[s] = count;
                s_RemoteAt[s] = s_Frames;
            }
            /* Andere scene, ander nummer of niets meer gehoord : dat zegt niet dat het vuur op is. */
            const bool known = want.m_Serial != 0 && want.m_Scope.Matches(peerStage) && s_RemoteAt[s] != 0
                && s_Frames - s_RemoteAt[s] <= StaleFrames;
            if (c.m_State != CopyState::None && (!c.m_Scope.Matches(peerStage) || (known && c.m_Serial != want.m_Serial)
                    || (!known && c.m_State == CopyState::Requested)))
                Release(s);
            if (!known)
                return;
            if (want.m_State == State_Gone) {
                if (c.m_State == CopyState::Alive && s_Frames == c.m_SeenAt) {
                    const bool ok = coop::game::DeleteActor(c.m_Actor);
                    if (Log())
                        Logging.Log("[botw-coop] kampvuur : hout nr.%u is op bij de partner, hier verwijderd %s", c.m_Serial, ok ? "" : "GEWEIGERD");
                    Release(s);
                } else if (c.m_State == CopyState::Requested) {
                    Release(s);
                }
                return;
            }
            switch (c.m_State) {
                case CopyState::None:
                    if (Dist2(want.m_Pos, s_PlayerPos) > ShowRadius * ShowRadius)
                        return;
                    /* Na een nieuwe verbinding : dezelfde kopie weer oppakken in plaats van een tweede te maken. */
                    for (const Foreign& f : s_Foreign)
                        if (f.m_Actor != 0 && s_Frames - f.m_SeenAt <= ScanEvery && Dist2(f.m_Pos, want.m_Pos) < SameSpot * SameSpot
                            && !InUse(f.m_Actor)) {
                            c.m_Scope = peerStage;
                            c.m_State = CopyState::Alive;
                            c.m_Serial = want.m_Serial;
                            c.m_Actor = f.m_Actor;
                            c.m_Since = s_Frames;
                            c.m_SeenAt = f.m_SeenAt;
                            return;
                        }
                    s_Handles[s] = coop::game::ActorHandle {};
                    if (!coop::game::RequestCreateActor(WoodActor, want.m_Pos, s_Handles[s]))
                        return;
                    c.m_Scope = peerStage;
                    c.m_State = CopyState::Requested;
                    c.m_Serial = want.m_Serial;
                    c.m_Since = s_Frames;
                    return;
                case CopyState::Requested: {
                    const int status = coop::game::GetHandleStatus(s_Handles[s]);
                    if (status == 2) {
                        c.m_Actor = coop::game::ReleaseAndWakeActor(s_Handles[s]);
                        if (c.m_Actor != 0) {
                            Remember(c.m_Actor);
                            c.m_State = CopyState::Alive;
                            c.m_Since = c.m_SeenAt = s_Frames;
                            if (Log())
                                Logging.Log("[botw-coop] kampvuur : hout nr.%u van de partner neergelegd op (%.1f, %.1f, %.1f)", c.m_Serial,
                                    static_cast<double>(want.m_Pos[0]), static_cast<double>(want.m_Pos[1]), static_cast<double>(want.m_Pos[2]));
                            return;
                        }
                    } else if (!s_Handles[s].m_Failed && status != 3 && status != 5 && s_Frames - c.m_Since <= RequestTimeout) {
                        return;
                    }
                    coop::game::CancelActorRequest(s_Handles[s]);
                    c.m_State = CopyState::Dead;
                    if (Log())
                        Logging.Log("[botw-coop] kampvuur : hout nr.%u van de partner maken mislukt (status %d)", c.m_Serial, status);
                    return;
                }
                case CopyState::Alive:
                    if (s_Frames == c.m_SeenAt)
                        UpdateFlame(c, want);
                    else if (s_Frames - c.m_SeenAt > GoneFrames)
                        c.m_State = CopyState::Dead; /* hier opgebrand of ontladen : niet opnieuw maken */
                    return;
                case CopyState::Dead:
                    return;
            }
        }
    }

    void OnFrame() {
        s_Frames++;
        if (!coop::config::g_PlacedFireSync)
            return;
        const auto stage = coop::game::ReadLoadedStage();
        if (stage.m_Revision == 0 || stage.m_Revision != s_Revision) {
            s_Revision = stage.m_Revision;
            for (int s = 0; s < Slots; s++) {
                s_Own[s] = Own {};
                g_Local[s].Store({});
                if (s_Copies[s].m_State != CopyState::Requested) /* een aanvraag wordt na het laden ingetrokken */
                    s_Copies[s] = Copy {};
            }
            for (Foreign& f : s_Foreign)
                f = Foreign {};
            return;
        }
        coop::game::PlayerState st;
        if (!coop::game::ReadPlayer(st) || st.m_PlayerActor == 0)
            return;
        std::memcpy(s_PlayerPos, st.m_Pos, sizeof(s_PlayerPos));
        if (s_Frames % ScanEvery == 2) { /* niet samen met de rondes van de vijanden */
            ScanLocal();
            for (Copy& c : s_Copies)
                if (c.m_State == CopyState::Alive)
                    for (const Foreign& f : s_Foreign)
                        if (f.m_Actor == c.m_Actor)
                            c.m_SeenAt = f.m_SeenAt;
        }
        const auto peerStage = coop::session::g_Remote.ScopeInStage(stage);
        for (int s = 0; s < Slots; s++)
            ApplyRemote(s, peerStage);
    }

}
