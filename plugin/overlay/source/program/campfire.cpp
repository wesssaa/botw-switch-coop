#include "campfire.hpp"

#include "campfire_rules.hpp"
#include "clock.hpp"
#include "config.hpp"
#include "game.hpp"
#include "log_budget.hpp"
#include "player_rows.hpp"
#include "pops.hpp"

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
        constexpr float         SameSpot = 1.0f;    /* m : hetzelfde vuur */
        constexpr std::uint64_t AdoptFrames = 150;  /* ~5 s van niemand : dan is het van ons */
        constexpr int           AskScans = 3;       /* zo lang anders dan bij de maker voor wij het vragen */
        constexpr std::uint64_t AskEvery = 150;
        constexpr int           MaxAsks = 4;
        constexpr std::uint64_t StaleFrames = 150;  /* ~5 s niets gehoord */
        constexpr std::uint64_t RequestTimeout = 600;
        constexpr std::uint64_t RetryEvery = 45;
        constexpr int           MaxTries = 3;
        constexpr float         FlameReach = 1.0f;  /* m : hart van het hout tot het hart van de vlam */
        constexpr int           WarmScans = 4;      /* ~0,8 s (ScanEvery) */
        constexpr int           WarmPause = 50;     /* ~10 s : dooft het meteen weer door regen, dan niet blijven aansteken */

        struct Own {
            std::uintptr_t m_Actor = 0;
            std::uint32_t  m_Id = 0;
            std::uint32_t  m_Serial = 0;
            State          m_State = State_Placed;
            float          m_Pos[3] = {};
            std::uint64_t  m_Since = 0;
            std::uint64_t  m_SeenAt = 0;
            std::uint64_t  m_AskMs = 0;   /* laatst uitgevoerde vraag van de ander */
            int            m_Warm = 0;    /* metingen achter elkaar in een vlam van de partner ; onder 0 : even wachten */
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
            bool           m_Agreed = false; /* was hier al eens gelijk aan de maker : een verschil komt dan van deze kant */
            int            m_Differs = 0, m_Asks = 0;
            std::uint64_t  m_AskedAt = 0;
        };
        Copy s_Copies[CopySlots];
        coop::game::ActorHandle s_Handles[CopySlots]; /* het spel schrijft hierin tot de acteur klaar is */
        Fire s_LastRemote[CopySlots];
        std::uint32_t s_RemoteCount[CopySlots] = {};
        std::uint64_t s_RemoteAt[CopySlots] = {};

        /* Elke acteur die wij voor de ander maakten, tot ForeignFrames na de laatste keer dat hij in de lijst stond : nooit
           voor ons eigen hout aanzien. Volgnummer erbij : een adres kan later van een ander stuk hout zijn. */
        struct Foreign {
            std::uintptr_t m_Actor = 0;
            std::uint32_t  m_Id = 0;
            std::uint64_t  m_SeenAt = 0;
            std::uint64_t  m_FreeAt = 0; /* sinds wanneer geen maker meer */
            bool           m_MakerOut = false; /* de maker meldde het als laatste uit of op : nooit overnemen */
            bool           m_Told = false;
            float          m_Pos[3] = {};
        };
        Foreign s_Foreign[64];

        /* Hout dat wij doofden en dat nog onbrandbaar is of net niet meer (campfire_rules.hpp). */
        struct Damp {
            std::uintptr_t m_Actor = 0;
            std::uint32_t  m_Id = 0;
            std::uint64_t  m_Until = 0, m_LiftedAt = 0, m_Span = 0;
        };
        Damp s_Damp[32];

        /* Hout dat hier ligt en geen kopie is, ook te ver om te melden. */
        struct Wood {
            std::uintptr_t m_Actor = 0;
            std::uint64_t  m_SeenAt = 0;
            float          m_Pos[3] = {};
        };
        Wood s_Wood[32];
        int  s_WoodCount = 0;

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

        Damp* FindDamp(std::uintptr_t actor, std::uint32_t id) {
            for (Damp& d : s_Damp)
                if (d.m_Actor == actor) {
                    if (d.m_Id == id || d.m_Id == 0 || id == 0)
                        return &d;
                    d = Damp {}; /* adres van een vorige */
                }
            return nullptr;
        }

        /* Ons hout of een kopie aan of uit. Alleen vlak na een meting : de acteur is er dan. */
        bool SetWoodFire(std::uintptr_t actor, bool lit) {
            const std::uint32_t id = coop::game::GetActorId(actor);
            Damp* d = FindDamp(actor, id);
            if (lit) {
                if (d != nullptr) {
                    coop::game::AllowBurn(actor);
                    *d = Damp {};
                }
                return coop::game::SetSwitchTorchFire(actor, true);
            }
            for (Damp& f : s_Damp)
                if (d == nullptr && f.m_Actor == 0)
                    d = &f;
            if (d == nullptr) /* tabel vol : wel doven, niet onbrandbaar maken */
                return coop::game::SetSwitchTorchFire(actor, false);
            if (!coop::game::DampWood(actor))
                return false;
            *d = Damp { actor, id, s_Frames + DampFrames, 0, DampFrames };
            return true;
        }

        /* Elke meting, voor elk stuk hout dat er ligt. */
        void ServeDamp(std::uintptr_t actor, std::uint32_t id) {
            Damp* d = FindDamp(actor, id);
            if (d == nullptr || coop::game::GetActorState(actor) != 1)
                return;
            switch (NextDamp(s_Frames, d->m_Until, d->m_LiftedAt, coop::game::GetActorBurning(actor) == 1)) {
                case DampStep::Lift:
                    if (coop::game::AllowBurn(actor))
                        d->m_LiftedAt = s_Frames;
                    break;
                case DampStep::Again:
                    if (!coop::game::DampWood(actor))
                        break;
                    d->m_Span = LongerDamp(d->m_Span);
                    d->m_Until = s_Frames + d->m_Span;
                    d->m_LiftedAt = 0;
                    if (Log())
                        Logging.Log("[botw-coop] kampvuur : gedoofd hout vatte vanzelf weer vlam, nu %d beelden onbrandbaar", static_cast<int>(d->m_Span));
                    break;
                case DampStep::Done:
                    *d = Damp {};
                    break;
                case DampStep::Wait:
                    break;
            }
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
            ServeDamp(info.m_Actor, id);
            for (Foreign& f : s_Foreign)
                if (f.m_Actor == info.m_Actor && (f.m_Id == 0 || id == 0 || f.m_Id == id)) {
                    if (f.m_Id == 0)
                        f.m_Id = id; /* vlak na het maken is er soms nog geen volgnummer (leftovers.hpp) */
                    f.m_SeenAt = s_Frames;
                    std::memcpy(f.m_Pos, info.m_Pos, sizeof(f.m_Pos));
                    if (InUse(info.m_Actor)) {
                        f.m_FreeAt = 0;
                        return false;
                    }
                    if (f.m_FreeAt == 0)
                        f.m_FreeAt = s_Frames;
                    const std::uint64_t free = s_Frames - f.m_FreeAt;
                    if (f.m_MakerOut && !f.m_Told && free > AdoptFrames) {
                        f.m_Told = true;
                        if (Log())
                            Logging.Log("[botw-coop] kampvuur : de maker meldde dit hout als laatste uit, wij nemen het niet over");
                    }
                    if (!MayAdopt(free, AdoptFrames, f.m_MakerOut) || AnyRequested()
                        || Dist2(info.m_Pos, s_PlayerPos) > OwnRadius * OwnRadius)
                        return false;
                    f = Foreign {};
                    if (Log())
                        Logging.Log("[botw-coop] kampvuur : de maker meldt zijn hout niet meer, wij nemen het over");
                    break;
                }
            if (info.m_Name == nullptr || info.m_HashId != 0 || std::strcmp(info.m_Name, WoodActor) != 0
                || coop::game::GetActorState(info.m_Actor) != 1)
                return false;
            if (s_WoodCount < static_cast<int>(sizeof(s_Wood) / sizeof(s_Wood[0]))) {
                Wood& w = s_Wood[s_WoodCount++];
                w.m_Actor = info.m_Actor;
                w.m_SeenAt = s_Frames;
                std::memcpy(w.m_Pos, info.m_Pos, sizeof(w.m_Pos));
            }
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
            /* De fakkel van de partner steekt in zijn wereld alleen zijn kopie van ons hout aan : hier dus ook. */
            if (own->m_Warm < 0)
                own->m_Warm++;
            else if (burning != 0 || coop::pops::FlameDistance(info.m_Pos) > FlameReach)
                own->m_Warm = 0;
            else if (++own->m_Warm >= WarmScans) {
                own->m_Warm = -WarmPause;
                const bool ok = SetWoodFire(info.m_Actor, true);
                if (Log())
                    Logging.Log("[botw-coop] kampvuur : ons hout nr.%u aan de vlam van de partner %s", own->m_Serial, ok ? "aangestoken" : "NIET GELUKT");
            }
            return false;
        }

        /* De ander stak zijn kopie van ons hout aan, of ze doofde bij hem. Alleen vlak na een meting : de acteur is er dan. */
        void ServeAsk(int s, int row) {
            Own& o = s_Own[s];
            Ask ask;
            if (!g_AskIncoming[row * Slots + s].TryLoad(ask) || ask.m_Serial != o.m_Serial || ask.m_TimeMs <= o.m_AskMs
                || ask.m_Scope.m_StageRevision != s_Revision || coop::clock::NowMs() - ask.m_TimeMs > AskLifetimeMs)
                return;
            o.m_AskMs = ask.m_TimeMs;
            if (ask.m_Lit == (o.m_State == State_Burning))
                return;
            const bool ok = SetWoodFire(o.m_Actor, ask.m_Lit);
            if (Log())
                Logging.Log("[botw-coop] kampvuur : de partner %s ons hout nr.%u%s", ask.m_Lit ? "stak zijn kopie aan, hier ook" : "zag zijn kopie doven, hier ook",
                    o.m_Serial, ok ? "" : " NIET GELUKT");
        }

        void ScanLocal() {
            s_WoodCount = 0;
            coop::game::ForEachNamedActor([](const char* name) { return std::strcmp(name, WoodActor) == 0; }, OnScan, nullptr);
            for (Damp& d : s_Damp) /* zijn adres is nu van iets anders dan hout : dat ziet OnScan niet */
                if (d.m_Actor != 0 && d.m_Id != 0 && coop::game::IsActorListed(d.m_Actor))
                    if (const auto id = coop::game::GetActorId(d.m_Actor); id != 0 && id != d.m_Id)
                        d = Damp {};
            for (int s = 0; s < Slots; s++)
                if (s_Own[s].m_Actor != 0 && s_Own[s].m_SeenAt == s_Frames)
                    for (int row = 0; row < coop::players::Max; row++)
                        ServeAsk(s, row);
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

        void UpdateFlame(int s, Copy& c, const Fire& want) {
            if (s_Frames - c.m_Since < SettleFrames || coop::game::GetActorState(c.m_Actor) != 1)
                return;
            const int burning = coop::game::GetActorBurning(c.m_Actor);
            if (burning < 0)
                return;
            const bool lit = want.m_State == State_Burning;
            if (lit == c.m_Lit) { /* al overgenomen ; daarna hier veranderd : de maker vragen */
                if ((burning == 1) == lit) {
                    c.m_Agreed = true;
                    c.m_Differs = c.m_Asks = 0;
                } else if (c.m_Agreed && ++c.m_Differs >= AskScans && c.m_Asks < MaxAsks
                    && (c.m_AskedAt == 0 || s_Frames - c.m_AskedAt >= AskEvery)) {
                    c.m_Asks++;
                    c.m_AskedAt = s_Frames;
                    g_AskOutgoing[s].Store({ c.m_Scope, coop::clock::NowMs(), c.m_Serial, coop::players::g_Rows.Owner(s / Slots), burning == 1 });
                    if (Log())
                        Logging.Log("[botw-coop] kampvuur : hout nr.%u van de partner %s hier, aan hem gevraagd", c.m_Serial,
                            burning == 1 ? "vat vlam" : "dooft");
                }
                return;
            }
            c.m_Agreed = false;
            c.m_Differs = c.m_Asks = 0;
            if ((burning == 1) == lit || c.m_Tries >= MaxTries) {
                if (Log())
                    Logging.Log("[botw-coop] kampvuur : hout nr.%u van de partner %s%s (toestand %03d)", c.m_Serial, lit ? "brandt" : "is uit",
                        (burning == 1) == lit ? "" : " NIET GELUKT", coop::game::GetFireDetail(c.m_Actor));
                if (Damp* d = FindDamp(c.m_Actor, coop::game::GetActorId(c.m_Actor)); lit && d != nullptr) {
                    coop::game::AllowBurn(c.m_Actor);
                    *d = Damp {}; /* het hoort weer te branden */
                }
                c.m_Lit = lit;
                c.m_Tries = 0;
                c.m_LastTry = 0;
                return;
            }
            if (c.m_LastTry != 0 && s_Frames - c.m_LastTry < RetryEvery)
                return;
            c.m_LastTry = s_Frames;
            c.m_Tries++;
            SetWoodFire(c.m_Actor, lit);
        }

        /* Dit hout, dat hier al ligt, is voortaan de kopie van want. */
        void Take(Copy& c, std::uintptr_t actor, std::uint64_t seenAt, const Fire& want, const coop::session::SpatialScope& peerStage) {
            c.m_Scope = peerStage;
            c.m_State = CopyState::Alive;
            c.m_Serial = want.m_Serial;
            c.m_Actor = actor;
            c.m_Since = s_Frames;
            c.m_SeenAt = seenAt;
            c.m_Lit = want.m_State != State_Burning; /* eerst gelijk maken aan de maker */
        }

        /* Ligt er hier al hout van onszelf op die plek ? true : klaar, geen nieuwe kopie maken. */
        bool TakeOwnWood(Copy& c, int maker, const Fire& want, const coop::session::SpatialScope& peerStage) {
            for (int i = 0; i < s_WoodCount; i++) {
                const Wood& w = s_Wood[i];
                if (s_Frames - w.m_SeenAt > ScanEvery || Dist2(w.m_Pos, want.m_Pos) >= SameSpot * SameSpot || InUse(w.m_Actor))
                    continue;
                for (int k = 0; k < Slots; k++)
                    if (s_Own[k].m_Actor == w.m_Actor) {
                        if (coop::session::g_LocalId < maker)
                            return true; /* wij houden het, hij laat het zijne los */
                        s_Own[k] = Own {};
                        g_Local[k].Store({});
                    }
                Remember(w.m_Actor);
                Take(c, w.m_Actor, w.m_SeenAt, want, peerStage);
                if (Log())
                    Logging.Log("[botw-coop] kampvuur : hout nr.%u van de partner lag hier al", want.m_Serial);
                return true;
            }
            return false;
        }

        /* Ligt daar al de kopie van een andere speler ? Dan even wachten : een van die twee neemt het hout van de ander over. */
        bool ShownForOther(int s, const Fire& want) {
            for (const Foreign& f : s_Foreign)
                if (f.m_Actor != 0 && s_Frames - f.m_SeenAt <= ScanEvery && Dist2(f.m_Pos, want.m_Pos) < SameSpot * SameSpot)
                    for (int k = 0; k < CopySlots; k++)
                        if (k / Slots != s / Slots && s_Copies[k].m_State == CopyState::Alive && s_Copies[k].m_Actor == f.m_Actor)
                            return true;
            return false;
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
                    || (!known && c.m_State != CopyState::Dead)))
                Release(s);
            if (!known)
                return;
            if (c.m_State == CopyState::Alive)
                for (Foreign& f : s_Foreign)
                    if (f.m_Actor == c.m_Actor)
                        f.m_MakerOut = want.m_State != State_Burning;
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
                            Take(c, f.m_Actor, f.m_SeenAt, want, peerStage);
                            return;
                        }
                    if (TakeOwnWood(c, coop::players::g_Rows.Owner(s / Slots), want, peerStage) || ShownForOther(s, want))
                        return;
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
                            c.m_Lit = want.m_State != State_Burning; /* zulk hout begint brandend, ook als het bij de maker uit is */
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
                        UpdateFlame(s, c, want);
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
            }
            for (Copy& c : s_Copies)
                if (c.m_State != CopyState::Requested) /* een aanvraag wordt na het laden ingetrokken */
                    c = Copy {};
            for (Foreign& f : s_Foreign)
                f = Foreign {};
            for (Damp& d : s_Damp)
                d = Damp {};
            s_WoodCount = 0;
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
        for (int s = 0; s < CopySlots; s++)
            ApplyRemote(s, coop::players::RowScope(s / Slots, stage));
    }

}
