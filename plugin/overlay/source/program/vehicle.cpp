#include "vehicle.hpp"

#include "anim_state.hpp"
#include "game.hpp"
#include "horse_follow.hpp"
#include "leftovers.hpp"
#include "parked.hpp"
#include "remote_actor.hpp"

#include "lib.hpp"
#include <lib/log/logger_mgr.hpp>

#include <cmath>
#include <cstring>

namespace coop::vehicle {

    namespace {

        struct Info {
            const char* m_Local;   /* acteur van het spel bij Link */
            const char* m_Shown;   /* model-acteur bij de pop (tools/build_puppet.py, VEHICLES) */
            const char* m_Label;
        };
        constexpr Info Infos[KindCount] = {
            { nullptr, nullptr, "geen" },
            { "GameROMMotorcycle", "CoopBike", "motor" },
            { "PlayerStole2", "CoopGlider", "paraglider" },
            { "PlayerStole2_Vagrant", "CoopGliderV", "paraglider (Vagrant)" },
        };
        constexpr const char* LocalName = Infos[Bike].m_Local; /* testgereedschap */

        constexpr int ScanEvery = 3;         /* 10 metingen per seconde bij 30 beelden/s */
        constexpr float MaxDistance = 3.0f;  /* de motor waar Link op zit staat vlak bij hem */

        /* out = inverse(a) * b, starre matrices 3x4 (rijen). */
        void Relative(const float* a, const float* b, float* out) {
            const float t[3] = { b[3] - a[3], b[7] - a[7], b[11] - a[11] };
            for (int r = 0; r < 3; r++) {
                for (int c = 0; c < 3; c++)
                    out[r * 4 + c] = a[r] * b[c] + a[4 + r] * b[4 + c] + a[8 + r] * b[8 + c];
                out[r * 4 + 3] = a[r] * t[0] + a[4 + r] * t[1] + a[8 + r] * t[2];
            }
        }

        /* out = a * b. */
        void Compose(const float* a, const float* b, float* out) {
            for (int r = 0; r < 3; r++) {
                for (int c = 0; c < 3; c++)
                    out[r * 4 + c] = a[r * 4] * b[c] + a[r * 4 + 1] * b[4 + c] + a[r * 4 + 2] * b[8 + c];
                out[r * 4 + 3] = a[r * 4] * b[3] + a[r * 4 + 1] * b[7] + a[r * 4 + 2] * b[11] + a[r * 4 + 3];
            }
        }

        template <typename T>
        bool TryRead(const SeqValue<T>& value, T& out) {
            for (int attempt = 0; attempt < 64; attempt++)
                if (value.TryLoad(out))
                    return true;
            return false;
        }

        /* Welk voertuig past bij wat Link nu doet ; actor = 0 als het er niet is. */
        std::uint32_t FindLocal(const float pos[3], std::uintptr_t& actor) {
            const std::uint8_t c = coop::anim_state::Local();
            std::uint32_t first = None, last = None;
            if (c == coop::anim_state::Bike || c == coop::anim_state::Wheelie)
                first = last = Bike;
            else if (c == coop::anim_state::Glide) {
                first = Glider;
                last = GliderVagrant;
            }
            for (std::uint32_t k = first; k != None && k <= last; k++)
                if ((actor = coop::game::FindActor(Infos[k].m_Local, pos, MaxDistance)) != 0)
                    return k;
            return None;
        }

        constexpr int MaxMisses = 5;
        std::uint64_t s_LocalFrames = 0;
        std::uint32_t s_LocalKind = None;
        int s_LocalLogs = 0;

        /* Geparkeerde motor van deze speler. */
        constexpr int ParkedScanEvery = 9;       /* ongeveer 3 metingen per seconde */
        constexpr int ParkedMaxMisses = 3;
        /* Eigen motor die al eens actief was : die mag op afstand in slaap vallen (Sleep) en telt dan nog als geparkeerd. */
        struct OwnBike {
            std::uintptr_t m_Actor = 0;
            std::uint32_t m_Id = 0;
            std::uint64_t m_Stage = 0;
        };
        OwnBike s_OwnBike {};
        Parked s_LocalParked {};
        int s_ParkedMisses = 0;
        int s_ParkedLogs = 0;

        bool FindOwnBike(const coop::game::ActorInfo& info, void* user) {
            /* Alleen een actief acteur (Calc) : het spel kan er ook een slapend klaarzetten, zoals bij de ijspilaren. */
            if (info.m_Name == nullptr || std::strcmp(info.m_Name, Infos[Bike].m_Local) != 0
                || coop::game::GetActorState(info.m_Actor) != 1)
                return false;
            *static_cast<std::uintptr_t*>(user) = info.m_Actor;
            return true;
        }

        /* riding : Link zit erop (VEH), dan staat hij niet geparkeerd. */
        void MeasureParked(bool ready, bool riding) {
            const auto stage = coop::game::ReadLoadedStage();
            Parked p {};
            p.m_Scope.m_StageRevision = stage.m_Revision;
            std::uintptr_t actor = 0;
            if (ready && !riding && stage.m_Revision != 0)
                coop::game::ForEachListedActor(FindOwnBike, &actor);
            if (actor != 0)
                s_OwnBike = OwnBike { actor, coop::game::GetActorId(actor), stage.m_Revision };
            else if (!ready || s_OwnBike.m_Stage != stage.m_Revision)
                s_OwnBike = OwnBike {};
            else if (!riding && s_OwnBike.m_Id != 0 && coop::game::IsActorListed(s_OwnBike.m_Actor)
                     && coop::game::GetActorId(s_OwnBike.m_Actor) == s_OwnBike.m_Id && coop::game::GetActorState(s_OwnBike.m_Actor) == 2)
                actor = s_OwnBike.m_Actor;
            if (actor != 0) {
                p.m_Kind = Bike;
                coop::game::GetActorMtx(actor, p.m_Mtx);
                s_ParkedMisses = 0;
            } else if (ready && !riding && s_LocalParked.m_Kind != None && s_LocalParked.m_Scope.m_StageRevision == stage.m_Revision
                       && ++s_ParkedMisses <= ParkedMaxMisses)
                return;     /* gemiste meting : het laatste blijft staan */
            if (p.m_Kind != s_LocalParked.m_Kind && s_ParkedLogs++ < 40)
                Logging.Log("[botw-coop] geparkeerde motor : %s (%.2f, %.2f, %.2f)", p.m_Kind == Bike ? "staat op" : riding ? "opgestapt" : "weg",
                    static_cast<double>(p.m_Mtx[3]), static_cast<double>(p.m_Mtx[7]), static_cast<double>(p.m_Mtx[11]));
            s_LocalParked = p;
            g_LocalParked.Store(p);
        }

        enum class State { Idle, Requested, Alive, Failed, GaveUp };
        constexpr int BlendFrames = 8;

        /*
         * Een model-acteur van de partner. Twee stuks : onder de pop, en de geparkeerde motor. Elk met een eigen poignee,
         * zoals de pop : een aanvraag die niet meer nodig is wordt geannuleerd. Zoeken op naam vond ook een motor die net
         * gewist werd, en een vergeten aanvraag liet een lege motor staan (review 21-12-2026).
         */
        struct Copy {
            const char* m_Label;
            State m_State = State::Idle;
            std::uintptr_t m_Actor = 0;
            std::uint32_t m_Id = 0;
            coop::game::ActorHandle m_Handle {};
            std::uint64_t m_Frames = 0;
            std::uint64_t m_Since = 0;
            std::uint64_t m_RetryAfter = 0;      /* beelden wachten in Failed */
            int m_Failures = 0;
            std::uint32_t m_Kind = None;         /* soort waarvoor m_State geldt */
            int m_Missing = 0;                   /* beelden achter elkaar niet te vinden (leftovers.hpp) */
            float m_At[12] = {};                 /* waar het model nu staat */
            float m_From[12] = {};               /* overgenomen model : schuift in BlendFrames beelden naar zijn nieuwe plek */
            int m_Blend = 0;

            bool Shown() const { return m_State == State::Alive && IsOurs(); }

            /* Zelfde model, andere taak : opstappen en afstappen wissen of maken niets meer. from is Shown(). */
            void Take(Copy& from) {
                Clear(true);
                m_Kind = from.m_Kind;
                m_State = State::Alive;
                m_Actor = from.m_Actor;
                m_Id = from.m_Id;
                m_Missing = from.m_Missing;
                m_Failures = from.m_Failures;
                m_Since = m_Frames;
                std::memcpy(m_At, from.m_At, sizeof(m_At));
                std::memcpy(m_From, from.m_At, sizeof(m_From));
                m_Blend = BlendFrames;
                from.m_Actor = 0;
                from.m_State = State::Idle;
                from.m_Kind = None;
            }

            void Put(const float world[12]) {
                float to[12];
                std::memcpy(to, world, sizeof(to));
                if (m_Blend > 0) {
                    coop::rune_stream::Mix(m_From, to, 1.0f - static_cast<float>(m_Blend) / (BlendFrames + 1), m_At);
                    m_Blend--;
                } else
                    std::memcpy(m_At, to, sizeof(m_At));
                coop::game::SetActorMtx(m_Actor, m_At);
            }

            /* Ook de naam : is het adres hergebruikt, dan blijven we van dat andere acteur af (zoals de eigen motor). */
            bool IsOurs() const {
                return coop::leftovers::Is(m_Actor, m_Id, Infos[m_Kind].m_Shown);
            }

            void Fail(const char* why) {
                coop::leftovers::Add(m_Actor, m_Id, Infos[m_Kind].m_Shown);
                m_Actor = 0;
                m_Since = m_Frames;
                m_RetryAfter = 150ull << (m_Failures < 5 ? m_Failures : 5);   /* 5, 10, 20, 40 s : herhaald aanmaken beschadigde het spelgeheugen (rn9) */
                m_State = ++m_Failures >= 5 ? State::GaveUp : State::Failed;
                Logging.Log("[botw-coop] %s van de partner : \"%s\" %s (mislukking %d/5)", m_Label, Infos[m_Kind].m_Shown, why, m_Failures);
            }

            void Clear(bool deleteActor) {
                if (m_State == State::Requested)
                    coop::game::CancelActorRequest(m_Handle);
                if (deleteActor && IsOurs()) {
                    coop::game::DeleteActor(m_Actor);
                    Logging.Log("[botw-coop] %s van de partner : %s weggehaald", m_Label, Infos[m_Kind].m_Label);
                } else if (deleteActor)
                    coop::leftovers::Add(m_Actor, m_Id, Infos[m_Kind].m_Shown);
                m_Actor = 0;
                m_State = State::Idle;
            }

            /* Weghalen, maar een lopende wachttijd (Failed, GaveUp) blijft : anders vroeg heen en weer lopen steeds opnieuw. */
            void Hide() {
                const State keep = m_State == State::Failed || m_State == State::GaveUp ? m_State : State::Idle;
                Clear(true);
                m_State = keep;
            }

            /* Een beeld : aanmaken als het nodig is, en op zijn plek zetten. m_Kind is niet None. */
            void Update(const float world[12]) {
                const char* const shown = Infos[m_Kind].m_Shown;
                if (m_State == State::Alive) {
                    const bool ours = IsOurs();
                    if (ours && coop::game::GetActorState(m_Actor) != 3)
                        m_Missing = 0;
                    else if (ours || ++m_Missing > coop::leftovers::MissingFrames)
                        Fail("door het spel gewist");
                    else {
                        if (m_Missing == 1)
                            Logging.Log("[botw-coop] %s van de partner : \"%s\" even niet te vinden (in de lijst %d, naam \"%.32s\", nummer %x -> %x, staat %d)",
                                m_Label, shown, coop::game::IsActorListed(m_Actor) ? 1 : 0, coop::game::GetActorName(m_Actor), m_Id,
                                coop::game::GetActorId(m_Actor), coop::game::GetActorState(m_Actor));
                        return;
                    }
                }

                switch (m_State) {
                    case State::GaveUp:
                        break;
                    case State::Idle: {
                        const float pos[3] = { world[3], world[7], world[11] };
                        m_Handle = coop::game::ActorHandle {};
                        if (coop::game::RequestCreateActor(shown, pos, m_Handle)) {
                            m_Since = m_Frames;
                            m_State = State::Requested;
                        } else {
                            Fail("geweigerd door het spel");
                        }
                        break;
                    }
                    case State::Requested: {
                        const int status = coop::game::GetHandleStatus(m_Handle);
                        const std::uintptr_t actor = status == 2 ? coop::game::ReleaseAndWakeActor(m_Handle) : 0;
                        if (actor != 0) {
                            const std::uint64_t waited = m_Frames - m_Since;
                            coop::leftovers::Forget(actor);
                            m_Actor = actor;
                            m_Id = coop::game::GetActorId(actor);
                            m_Missing = 0;
                            m_State = State::Alive;
                            m_Since = m_Frames;
                            m_Blend = 0;
                            Put(world);
                            Logging.Log("[botw-coop] %s van de partner : \"%s\" GEMAAKT na %lu frames (nummer %x, naam \"%.32s\") op (%.2f, %.2f, %.2f)", m_Label, shown, waited, m_Id,
                                coop::game::GetActorName(m_Actor),
                                static_cast<double>(world[3]), static_cast<double>(world[7]), static_cast<double>(world[11]));
                        } else if (m_Handle.m_Failed || status == 3 || status == 5 || m_Frames - m_Since > 600) {
                            coop::game::CancelActorRequest(m_Handle);
                            Fail("niet gemaakt");
                        }
                        break;
                    }
                    case State::Failed:
                        if (m_Frames - m_Since > m_RetryAfter)
                            m_State = State::Idle;
                        break;
                    case State::Alive:
                        if (m_Failures != 0 && m_Frames - m_Since > 1800)
                            m_Failures = 0;   /* een minuut goed gestaan */
                        Put(world);
                        break;
                }
            }
        };

        /* Statisch : het spel schrijft in de poignee tot het acteur klaar is (game.hpp). */
        Copy s_Ridden { "voertuig" };
        Copy s_Parked { "geparkeerde motor" };
        Pose s_Want {};
        std::uint32_t s_LastKind = None;     /* laatste echte soort onder de pop, waarvoor m_Failures telt */

        coop::parked::Gate s_ParkedGate;
        Parked s_ParkedWant {};
        Pose s_ParkedRide {};
        coop::horse_follow::Glide s_ParkedGlide;     /* hij rolt nog na het afstappen : gelijkmatig, niet per melding */
        std::uint64_t s_ParkedGlideMs = 0;
        std::uint64_t s_ParkedHoldUntilMs = 0;       /* net afgestapt : de plek (VPRK) komt iets later */
        constexpr std::uint64_t HoldMs = 1000;

        /* Afgestapt : het model onder de pop wordt de geparkeerde motor. */
        void Dismounted() {
            if (s_Ridden.m_Kind != Bike || !s_Ridden.Shown())
                return;
            s_Parked.Take(s_Ridden);
            s_ParkedGlide.Reset(s_Parked.m_At);
            s_Parked.m_Blend = 0;                    /* de weg ernaartoe doet s_ParkedGlide */
            s_ParkedHoldUntilMs = coop::clock::NowMs() + HoldMs;
        }

    }

    Pose ReadLocal() {
        static Pose s_Last {}; /* alleen de netwerkthread */
        Pose p;
        if (TryRead(g_Local, p))
            s_Last = p;
        return s_Last;
    }

    bool OnBike() { return s_LocalKind == Bike; }

    void OnFrameLocal() {
#ifdef COOP_REMOTE_PAD
        static int s_Spawned = 0;
        static bool s_TestRain = false;
        static const char* s_TestName = LocalName;
        if (s_TestRain && coop::game::IsWorldReady())
            coop::game::RequestWeather(2);
        if (const int n = g_TestSpawn.load(std::memory_order_acquire); n != s_Spawned && coop::game::IsWorldReady()) {
            s_Spawned = n;
            coop::game::PlayerState st;
            if (n % 1000 == 102) {
                s_TestRain = !s_TestRain;
                Logging.Log("[botw-coop] test : regen %s", s_TestRain ? "aan" : "uit");
            } else if (coop::game::ReadPlayer(st) && st.m_PlayerActor != 0) {
                float m[12];
                coop::game::GetActorMtx(st.m_PlayerActor, m);
                const float pos[3] = { m[3] + m[2] * 1.5f, m[7] + 0.5f, m[11] + m[10] * 1.5f };
                s_TestName = n % 1000 == 101 ? "GameRomHorseEpona" : LocalName;
                Logging.Log("[botw-coop] test : %s voor Link : %s", s_TestName == LocalName ? "motor" : "paard",
                    coop::game::RequestCreateActorAwake(s_TestName, pos) ? "gevraagd" : "geweigerd");
            }
        }
        static int s_TestLogs = 0;
        if (s_LocalFrames % 30 == 0 && s_TestLogs < 400) {
            coop::game::PlayerState st;
            if (coop::game::IsWorldReady() && coop::game::ReadPlayer(st) && st.m_PlayerActor != 0
                && coop::game::FindActor(s_TestName, st.m_Pos, 6.0f) != 0) {
                s_TestLogs++;
                float l[12], b[12];
                coop::game::GetActorMtx(st.m_PlayerActor, l);
                coop::game::GetActorMtx(coop::game::FindActor(s_TestName, st.m_Pos, 6.0f), b);
                Logging.Log("[botw-coop] test : anim %d, Link (%.2f %.2f %.2f) voor (%.2f %.2f %.2f), rijdier (%.2f %.2f %.2f) voor (%.2f %.2f %.2f)",
                    coop::anim_state::Local(), double(l[3]), double(l[7]), double(l[11]), double(l[2]), double(l[6]), double(l[10]),
                    double(b[3]), double(b[7]), double(b[11]), double(b[2]), double(b[6]), double(b[10]));
            }
        }
#endif
        if (++s_LocalFrames % ScanEvery != 0)
            return;
        Pose p {};
        coop::game::PlayerState st;
        if (coop::game::IsWorldReady() && coop::game::ReadPlayer(st) && st.m_PlayerActor != 0) {
            std::uintptr_t actor = 0;
            p.m_Kind = FindLocal(st.m_Pos, actor);
            if (p.m_Kind != None) {
                float link[12], m[12];
                coop::game::GetActorMtx(st.m_PlayerActor, link);
                coop::game::GetActorMtx(actor, m);
                Relative(link, m, p.m_Rel);
            }
            /* Een gemiste meting (zweven en vallen wisselen elkaar kort af) mag het voertuig bij de partner niet laten
               knipperen : het laatste blijft nog MaxMisses metingen staan (review 21-12-2026). */
            static Pose s_Held {};
            static int s_Misses = 0;
            if (p.m_Kind != None) {
                s_Held = p;
                s_Misses = 0;
            } else if (s_Held.m_Kind != None) {
                if (++s_Misses <= MaxMisses)
                    p = s_Held;
                else
                    s_Held = Pose {};
            }
        }
        if (p.m_Kind != s_LocalKind) {
            s_LocalKind = p.m_Kind;
            if (s_LocalLogs++ < 40)
                Logging.Log("[botw-coop] voertuig : %s, plek t.o.v. Link (%.2f, %.2f, %.2f)", Infos[p.m_Kind].m_Label,
                    static_cast<double>(p.m_Rel[3]), static_cast<double>(p.m_Rel[7]), static_cast<double>(p.m_Rel[11]));
        }
        g_Local.Store(p);
        if (s_LocalFrames % ParkedScanEvery == 0) {
            const std::uint8_t ride = coop::anim_state::Local();
            MeasureParked(coop::game::IsWorldReady() && st.m_PlayerActor != 0,
                p.m_Kind == Bike || ride == coop::anim_state::Bike || ride == coop::anim_state::Wheelie);
        }
    }

    void OnFramePuppet(const float puppetMtx[12]) {
        s_Ridden.m_Frames++;
        TryRead(g_Remote, s_Want);
        if (s_Want.m_Kind != s_Ridden.m_Kind) {
            Dismounted();
            if (s_Want.m_Kind == Bike && s_Parked.m_Kind == Bike && s_Parked.Shown())
                s_Ridden.Take(s_Parked);
            else
                s_Ridden.Clear(true);
            s_Ridden.m_Kind = s_Want.m_Kind;
            /* Alleen een andere soort begint opnieuw : anders remt niets het herhaald aanmaken bij snel op- en afstappen. */
            if (s_Ridden.m_Kind != None && s_Ridden.m_Kind != s_LastKind) {
                s_LastKind = s_Ridden.m_Kind;
                s_Ridden.m_Failures = 0;
            }
        }
        if (s_Ridden.m_Kind == None)
            return;
        float world[12];
        Compose(puppetMtx, s_Want.m_Rel, world);
        s_Ridden.Update(world);
    }

    void OnFrameParked() {
        coop::leftovers::Tick();
        s_Parked.m_Frames++;
        const auto world = s_ParkedGate.Check();
        if (world == coop::parked::World::Out || world == coop::parked::World::Loading) {
            s_Parked.Clear(world == coop::parked::World::Loading);
            s_Parked.m_Kind = None;
            s_Parked.m_Failures = 0;
            return;
        }
        if (world != coop::parked::World::Ready)
            return;

        TryRead(g_RemoteParked, s_ParkedWant);
        TryRead(g_Remote, s_ParkedRide);
        const Parked& p = s_ParkedWant;
        const bool riding = s_ParkedRide.m_Kind == Bike;
        float feet[3];
        if (!riding)
            Dismounted();
        else if (s_Ridden.m_Kind != Bike && s_Parked.m_Kind == Bike && s_Parked.Shown() && coop::remote_actor::PuppetPos(feet))
            return;                /* opgestapt : OnFramePuppet neemt dit model zo over */
        /* Zichtbaar alleen als p een motor meldt : bij soort 0 is de matrix leeg en mag hij nooit op een acteur komen. */
        const std::uint32_t kind = s_ParkedGate.Visible(p.m_Kind == Bike, riding, p.m_Scope, p.m_TimeMs, p.m_Mtx) ? Bike : None;
        if (kind == None && !riding && s_Parked.m_Kind == Bike && coop::session::g_Remote.IsActive()
            && coop::clock::NowMs() < s_ParkedHoldUntilMs) {
            s_ParkedGate.Hold();
            s_Parked.Update(s_Parked.m_At);
            return;
        }
        if (kind != s_Parked.m_Kind) {
            s_Parked.Hide();       /* eerst weg, met de oude soort ; m_Failures blijft tellen tot het laden */
            s_Parked.m_Kind = kind;
            s_ParkedGlide.Reset(p.m_Mtx);
            s_ParkedGlideMs = p.m_TimeMs;
        }
        if (kind == None)
            return;
        const auto now = coop::clock::NowMs();
        if (p.m_TimeMs != s_ParkedGlideMs) {
            s_ParkedGlideMs = p.m_TimeMs;
            s_ParkedGlide.Push(p.m_Mtx, now);
        }
        float at[12];
        s_ParkedGlide.At(now, at);
        s_Parked.Update(at);
    }

    void RemoveAll(bool deleteActors) {
        s_Ridden.Clear(deleteActors);
        s_Ridden.m_Kind = None;
        s_LastKind = None;
        s_Ridden.m_Failures = 0;
    }

}
