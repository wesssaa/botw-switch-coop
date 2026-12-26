#include "arrows.hpp"

#include "anim_state.hpp"
#include "bombs.hpp"
#include "champion_fx.hpp"
#include "clock.hpp"
#include "fire.hpp"
#include "game.hpp"
#include "leftovers.hpp"
#include "log_budget.hpp"
#include "minigame_archery.hpp"
#include "player_rows.hpp"
#include "session.hpp"
#include "weapons.hpp"

#include "lib.hpp"
#include <lib/log/logger_mgr.hpp>

#include <cstring>

/* Zie arrows.hpp. */
namespace coop::arrows {

    namespace {
        using namespace coop::arrow_rules;
        namespace fx = coop::champion_fx;

        coop::log_budget::Budget s_Logs { 120 };
        bool Log() { return s_Logs.Allow(); }

        float Distance(const float (&a)[3], const float (&b)[3]) {
            const float d[3] = { a[0] - b[0], a[1] - b[1], a[2] - b[2] };
            return Length(d);
        }

        /* ---- eigen pijlen ---- */

        constexpr std::uint64_t WatchMs = 4000;     /* zo lang na het richten zoeken we nog naar pijlen */
        constexpr std::uint64_t ShotMs = 700;       /* een pijl die ver weg voor het eerst gezien wordt, moet zo vers zijn */
        constexpr std::uint64_t SendMs = 50, GearMs = 1000, ReadyMs = 5000, FlightMs = 15000;
        constexpr float NearLink = 6.0f, FarFromLink = 220.0f; /* zo ver ruimt het spel hem zelf op : geen inslag */

        enum class Own { None, Watched, Flying, Done };
        struct Track {
            std::uintptr_t m_Actor = 0;
            std::uint32_t m_Id = 0, m_Kind = 0, m_Number = 0;
            Own m_State = Own::None;
            float m_Prev[3] = {}, m_Move[3] = {}, m_Velocity[3] = {};
            std::uint64_t m_SinceMs = 0, m_SentMs = 0;
            int m_Still = 0;
            int m_Bomb = BombUnread;                /* bompijl : ontploft, te nat, of nog niet (arrow_rules::BombLook) */
            bool m_Seen = false;
        };
        Track s_Tracks[48];
        std::uint32_t s_Number = 0;
        std::uint64_t s_BowMs = 0, s_ScanMs = 0, s_GearMs = 0, s_ReadyMs = 0, s_VolleyMs = 0;
        std::uint32_t s_Actions = 0, s_VolleyNow = 0, s_VolleySeen = 0;
        char s_Bow[48] = {}, s_Nocked[48] = {};
        std::uint32_t s_Volley = 1, s_ReadyCount = 0;
        int s_Equipped = -1, s_ReadyKind = -1; /* soort op de boog of uitgerust ; laatst gemeld */

        struct Scan {
            float m_Chest[3];
            std::uint64_t m_Now;
        };

        bool OnArrow(const coop::game::ActorInfo& info, void* user) {
            if (info.m_HashId != 0 || info.m_Name == nullptr)
                return false;
            const int kind = KindOf(info.m_Name);
            if (kind < 0)
                return false;
            const auto& scan = *static_cast<const Scan*>(user);
            const std::uint32_t id = coop::game::GetActorId(info.m_Actor);
            Track* slot = nullptr;
            for (Track& t : s_Tracks) {
                if (t.m_State != Own::None && t.m_Actor == info.m_Actor && t.m_Id == id) {
                    t.m_Seen = true;
                    return false;
                }
                /* Vol : de oudste die niet vliegt maakt plaats (pijlen in de grond). */
                if (t.m_State != Own::Flying && (slot == nullptr || (slot->m_State != Own::None && (t.m_State == Own::None || t.m_SinceMs < slot->m_SinceMs))))
                    slot = &t;
            }
            if (slot == nullptr)
                return false;
            *slot = Track {};
            slot->m_Actor = info.m_Actor;
            slot->m_Id = id;
            slot->m_Kind = static_cast<std::uint32_t>(kind);
            slot->m_SinceMs = scan.m_Now;
            slot->m_Seen = true;
            std::memcpy(slot->m_Prev, info.m_Pos, sizeof(slot->m_Prev));
            slot->m_State = Distance(info.m_Pos, scan.m_Chest) > NearLink && scan.m_Now - s_BowMs > ShotMs ? Own::Done : Own::Watched;
            return false;
        }

        /* Is er iemand om het aan te melden ? Boogschieten (minigame_archery) volgt onze pijlen ook als we alleen zijn. */
        bool Partners() { return coop::session::g_Remote.IsActive() || coop::players::Many(); }

        void Send(Phase phase, const Track& t, std::uint64_t revision, std::uint64_t now) {
            if (!Partners())
                return;
            Msg m;
            m.m_Scope.m_StageRevision = revision;
            m.m_Phase = phase;
            m.m_Kind = t.m_Kind;
            m.m_Number = t.m_Number;
            std::memcpy(m.m_Pos, t.m_Prev, sizeof(m.m_Pos));
            std::memcpy(m.m_Velocity, t.m_Velocity, sizeof(m.m_Velocity));
            m.m_TimeMs = now;
            if (!g_Outgoing.Push(m) && Log())
                Logging.Log("[botw-coop] pijlen : wachtrij vol, bericht %u over nr.%u VERLOREN", phase, t.m_Number);
        }

        void End(Track& t, bool hit, std::uint64_t revision, std::uint64_t now) {
            /* Natte bompijl : ingeslagen zonder ontploffing (DudImpact). */
            const bool dud = hit && t.m_Kind == Bomb && t.m_Bomb == BombDud;
            if (dud)
                std::memset(t.m_Velocity, 0, sizeof(t.m_Velocity));
            Send(hit ? Impact : Gone, t, revision, now);
            /* Het vuur begint bij de inslag. fire.cpp zag alleen dat de pijl verdween, en dat is pas seconden later. */
            if (hit && t.m_Kind == Fire && Partners())
                coop::fire::Announce(t.m_Actor, t.m_Prev, revision);
            if (Log())
                Logging.Log("[botw-coop] pijlen : onze %s nr.%u %s op (%.1f, %.1f, %.1f) na %lu ms", Names[t.m_Kind], t.m_Number,
                    dud ? "ingeslagen, te nat om te ontploffen," : hit ? "ingeslagen" : "uit het zicht", static_cast<double>(t.m_Prev[0]),
                    static_cast<double>(t.m_Prev[1]), static_cast<double>(t.m_Prev[2]), now - t.m_SinceMs);
            t.m_State = Own::Done;
        }

        void Follow(Track& t, const Scan& scan, float ms, std::uint64_t revision) {
            const std::uint64_t now = scan.m_Now;
            float pos[3];
            coop::game::GetActorPos(t.m_Actor, pos);
            const float move[3] = { pos[0] - t.m_Prev[0], pos[1] - t.m_Prev[1], pos[2] - t.m_Prev[2] };
            if (const int look = t.m_Kind == Bomb && t.m_Bomb != BombExploded ? coop::game::GetBombArrowLook(t.m_Actor) : -1; look >= 0)
                t.m_Bomb = look;
            const Own was = t.m_State;
            if (t.m_State == Own::Watched) {
                const float moved = Length(move);
                if (moved >= 0.05f && Distance(pos, scan.m_Chest) >= BowReach) {
                    if (!FromBow(scan.m_Chest, t.m_Prev, pos)) {
                        t.m_State = Own::Done;      /* van een ander, of hij valt alleen maar */
                        return;
                    }
                    t.m_State = Own::Flying;
                    t.m_Number = s_Number = s_Number % 65535 + 1;
                    t.m_SinceMs = now;
                    s_VolleyNow = now - s_VolleyMs < 300 ? s_VolleyNow + 1 : 1;
                    s_VolleyMs = now;
                    if (s_VolleyNow > s_VolleySeen && s_VolleyNow <= MaxVolley)
                        s_VolleySeen = s_VolleyNow;
                }
            }
            if (t.m_State == Own::Flying && coop::minigame_archery::OnArrow(t.m_Kind, t.m_SinceMs, t.m_Prev, pos, now))
                coop::game::DeleteActor(t.m_Actor);     /* volgend beeld is hij weg, dan melden we hem als ingeslagen */
            if (was == Own::Flying) {
                t.m_Still = Length(move) < 0.02f ? t.m_Still + 1 : 0;
                if (t.m_Still == 1)
                    return;                         /* een beeld stilstand is vaak alleen de klap in het beeld */
                if (Stopped(move, t.m_Move)) {
                    End(t, true, revision, now);
                    return;
                }
                if (now - t.m_SinceMs > FlightMs || Distance(pos, scan.m_Chest) > FarFromLink) {
                    End(t, false, revision, now);
                    return;
                }
            }
            for (int i = 0; i < 3; i++) {
                t.m_Prev[i] = pos[i];
                t.m_Move[i] = move[i];
                t.m_Velocity[i] = move[i] * 1000.0f / ms;
            }
            if (t.m_State != Own::Flying)
                return;
            if (const float speed = Length(t.m_Velocity); speed > MaxSpeed * 0.99f)
                for (float& v : t.m_Velocity)
                    v *= MaxSpeed * 0.99f / speed;
            if (now - t.m_SentMs < SendMs)
                return;
            if (t.m_SentMs == 0 && Log())
                Logging.Log("[botw-coop] pijlen : onze %s nr.%u vliegt, %.0f m/s, vanaf (%.1f, %.1f, %.1f)", Names[t.m_Kind], t.m_Number,
                    static_cast<double>(Length(t.m_Velocity)), static_cast<double>(pos[0]), static_cast<double>(pos[1]), static_cast<double>(pos[2]));
            t.m_SentMs = now;
            Send(Flying, t, revision, now);
        }

        /* Uitgeruste boog (hoeveel pijlen tegelijk ?) en pijl. Zonder boog of pijl : s_Equipped -1. */
        void ReadGear() {
            static coop::game::PouchEntry s_Gear[32];
            const int n = coop::game::ReadPouch(s_Gear, 32, 1u << 1 | 1u << 2);
            bool bow = false;
            s_Equipped = -1;
            for (int i = 0; i < n; i++) {
                const auto& e = s_Gear[i];
                if (!e.m_Equipped)
                    continue;
                if (e.m_Type == 2) {
                    s_Equipped = KindOf(e.m_Name);
                    continue;
                }
                bow = true;
                if (std::strcmp(s_Bow, e.m_Name) != 0) {
                    std::snprintf(s_Bow, sizeof(s_Bow), "%.*s", static_cast<int>(sizeof(s_Bow) - 1), e.m_Name);
                    s_VolleySeen = 0;
                }
                constexpr std::uint32_t SpreadFire = 0x10; /* WeaponModifier::AddSpreadFire (decompilatie, actWeapon.h) */
                s_Volley = VolleyOf(s_Bow, (e.m_Bonus.m_Flags & SpreadFire) != 0);
            }
            if (!bow)
                s_Equipped = -1;
        }

        /* Kopieen maken duurt seconden : de ander hoort al welke pijl we bij ons hebben voordat we richten, en elke 5 s weer. */
        void AnnounceGear(const char* nocked, const float (&at)[3], std::uint64_t revision, std::uint64_t now) {
            const bool fresh = nocked != nullptr && std::strcmp(nocked, s_Nocked) != 0;
            if (nocked == nullptr)
                s_Nocked[0] = '\0';
            else if (fresh)
                std::strncpy(s_Nocked, nocked, sizeof(s_Nocked) - 1);
            if (!fresh && now - s_GearMs < GearMs)
                return;
            s_GearMs = now;
            ReadGear();
            const int kind = nocked != nullptr ? KindOf(nocked) : s_Equipped;
            const std::uint32_t count = s_VolleySeen > s_Volley ? s_VolleySeen : s_Volley;
            if (kind < 0 || (kind == s_ReadyKind && count == s_ReadyCount && now - s_ReadyMs < ReadyMs))
                return;
            s_ReadyMs = now;
            s_ReadyKind = kind;
            s_ReadyCount = count;
            Track t;
            t.m_Kind = static_cast<std::uint32_t>(kind);
            t.m_Number = count;
            std::memcpy(t.m_Prev, at, sizeof(t.m_Prev));
            Send(Ready, t, revision, now);
        }

        void WatchOwn(const coop::game::PlayerState& st, std::uint64_t revision, std::uint64_t now) {
            const char* nocked = coop::weapons::NockedArrow();
            const std::uint32_t actions = coop::anim_state::g_LocalActions.load(std::memory_order_acquire);
            if (actions != s_Actions && coop::anim_state::g_LocalAction.load(std::memory_order_relaxed) == coop::anim_state::ActBowShoot)
                s_BowMs = now;
            s_Actions = actions;
            if (nocked != nullptr)
                s_BowMs = now;
            AnnounceGear(nocked, st.m_Pos, revision, now);

            bool flying = false;
            for (const Track& t : s_Tracks)
                flying |= t.m_State == Own::Flying;
            if (!flying && (s_BowMs == 0 || now - s_BowMs > WatchMs)) {
                for (Track& t : s_Tracks)
                    t = Track {};
                s_ScanMs = 0;
                return;
            }
            /* Spel op pauze : alles staat stil, dat is geen inslag. */
            if (coop::game::PauseReasons() != 0) {
                s_ScanMs = 0;
                return;
            }
            Scan scan { { st.m_Pos[0], st.m_Pos[1] + 1.3f, st.m_Pos[2] }, now };
            for (Track& t : s_Tracks)
                t.m_Seen = false;
            coop::game::ForEachNamedActor([](const char* name) { return KindOf(name) >= 0; }, OnArrow, &scan);
            const bool complete = coop::game::ActorListComplete();
            const float ms = s_ScanMs != 0 && now > s_ScanMs ? static_cast<float>(now - s_ScanMs < 200 ? now - s_ScanMs : 200) : 33.0f;
            const bool first = s_ScanMs == 0;
            s_ScanMs = now;
            for (Track& t : s_Tracks) {
                if (t.m_State == Own::None)
                    continue;
                if (t.m_Seen && coop::game::GetActorState(t.m_Actor) != 3) {
                    if (t.m_State != Own::Done && t.m_SinceMs != now && !first)
                        Follow(t, scan, ms, revision);
                } else if (t.m_Seen || complete) {
                    if (t.m_State == Own::Flying)
                        End(t, Distance(t.m_Prev, scan.m_Chest) < FarFromLink * 0.9f, revision, now);
                    t = Track {};
                }
            }
        }

        /* ---- pijlen van de partner ---- */

        constexpr int MaxCopies = 10, MaxFlights = 16;
        constexpr const char* Actors[KindCount] = { "CoopShot_NormalArrow", "CoopShot_FireArrow", "CoopShot_IceArrow",
                                                    "CoopShot_ElectricArrow", "CoopShot_BombArrow_A", "CoopShot_AncientArrow" };
        constexpr int SpareCopies = 2, MaxReady = 6; /* boven een schot, voor snel achter elkaar schieten */
        /* Hoe lang de pijl na de inslag te zien blijft ; een bompijl is meteen weg. Het licht aan zijn punt neemt zijn schaal over,
           het effect van de inslag niet (champion_fx.hpp, Place). */
        constexpr std::uint64_t ShowMs[KindCount] = { 8000, 3000, 2500, 2500, 0, 2500 };
        constexpr std::uint64_t LoopMs = 1500;      /* vanaf dan mag een nieuwe pijl de kopie hebben */
        constexpr std::uint64_t EffectMs = 4000;    /* zo lang blijft de kopie staan voor zijn effect en geluid */
        constexpr std::uint64_t SilentMs = 1500, LateMs = 2500, KeepMs = 20000, CreateMs = 40000;
        constexpr std::uint64_t RetryMs = 10000;    /* na een mislukte aanvraag, en elke keer langer */
        constexpr float TipReach = 0.7f;            /* van de plek van de pijl tot waar hij in de grond verdwijnt */
#ifdef COOP_TEST_KIT
        constexpr std::uint32_t MaxBlasts = 3;
        constexpr float ParkDepth = 40.0f, FollowDepth = 10.0f; /* zo diep onder ons, en onder een bompijl in de vlucht, wacht een bom */
        std::uint64_t s_BlastMs = 0;                /* laatste bompijl van manier 2 */
        /* Manier 2 voor de bompijl : een onzichtbare echte bom met het beeld van de pijl (bombs.cpp). testmaat "pijl variant 2"
           kiest hem met het nummer van de pijl. */
        bool ByBomb(std::uint32_t kind, std::uint32_t number) { return kind == Bomb && (number & 0xffff) / 10000 == 2; }
#endif
        constexpr float ShowRadius = 200.0f;
        constexpr int Refused = 100;                /* s_Failures : het spel kent de acteur niet, nooit meer vragen */

        struct Effect {
            const char* m_Name;
            fx::Part m_Part;
        };
        /* Sleutels uit ELink2DB en SLink2DB van 1.9.0, bij de gebruiker van die pijl. De eerste is altijd het beeld van de inslag.
           IceArrow Chemical_IceMagic en ElectricArrow Chemical_Electricity zijn in ELink leeg (DummyBlankEffect) : daar zit de
           klap in ArrowHit (ArrowHit_Ice, ArrowHit_Elec). */
        constexpr int HitEffects = 3;
        constexpr Effect Hits[KindCount][HitEffects] = {
            { { "ArrowHit", fx::Both }, { "ArrowGroundHit", fx::Sound }, {} },
            { { "ArrowHit", fx::Both }, { "Chemical_BurnStart", fx::Sound }, {} },
            { { "ArrowHit", fx::Both }, { "Chemical_IceMagic", fx::Sound }, {} },
            { { "ArrowHit", fx::Both }, { "Chemical_Electricity", fx::Sound }, { "HitAdditional_ChemicalToGround", fx::Sound } },
            { { "Chemical_Explosion", fx::Both }, {}, {} },         /* de oranje bomexplosie (Explosion_Depth_1), zonder schade */
            { { "ArrowHit", fx::Both }, { "HitAdditional_ChemicalToGround", fx::Sound }, {} },
        };
        constexpr Effect Heads[KindCount] = { {}, { "ArrowHead", fx::Both }, { "ArrowHead", fx::Both }, { "ArrowHead", fx::Both },
                                              { "Spark", fx::Visual }, { "Blade", fx::Visual } };
        /* FinishArrow : ArrowHead en ArrowTail zijn leeg (@Blank), de blauwe bladen en streep heten Blade en Blur. */
        constexpr const char* Tails[KindCount] = { "ArrowTail", "ArrowTail", "ArrowTail", "ArrowTail", "ArrowTail", "Blur" };

        enum class CopyState { None, Requested, Alive };
        struct Copy {
            CopyState m_State = CopyState::None;
            std::uint32_t m_Kind = 0;
            std::uintptr_t m_Actor = 0;
            std::uint32_t m_Id = 0;                 /* leftovers.hpp */
            int m_Missing = 0;
            int m_Flight = -1;
            std::uint64_t m_SinceMs = 0;            /* aangevraagd, of vrij sinds */
            std::uint64_t m_LoopMs = 0;             /* laatst gekeken of licht en spoor nog spelen ; 0 : nog niet gevlogen */
            fx::Pair m_Head, m_Tail, m_Shoot, m_Hit[HitEffects];
        };
        Copy s_Copies[MaxCopies];
        coop::game::ActorHandle s_Handles[MaxCopies]; /* vast geheugen : het spel schrijft erin tot de acteur klaar is */

        struct Flight {
            bool m_Used = false, m_Landing = false, m_Hit = false, m_Blast = false, m_Dud = false;
            int m_HitFrames = 0;
            std::uint32_t m_Kind = 0, m_Number = 0;
            int m_Copy = -1;
            Path m_Path;
            std::uint64_t m_HeardMs = 0, m_HitMs = 0;
        };
        Flight s_Flights[MaxFlights];
        std::uint64_t s_WantMs[KindCount] = {};
        std::uint32_t s_WantCount[KindCount] = {}, s_WantRow[KindCount] = {};
        int s_Failures[KindCount] = {};
        std::uint64_t s_RetryAt[KindCount] = {};

        void StopEffects(Copy& c) {
#ifdef COOP_TEST_KIT
            if (c.m_Kind == Bomb)
                fx::RedirectExplosion(0, 0);
#endif
            fx::Stop(c.m_Head);
            fx::Stop(c.m_Tail);
            fx::Stop(c.m_Shoot);
            for (fx::Pair& p : c.m_Hit)
                fx::Stop(p);
            c.m_LoopMs = 0;
        }

        void RemoveCopy(int i) {
            Copy& c = s_Copies[i];
            if (c.m_Flight >= 0)
                s_Flights[c.m_Flight].m_Copy = -1;
            if (c.m_State == CopyState::Requested)
                coop::game::CancelActorRequest(s_Handles[i]);
            else if (c.m_State == CopyState::Alive) {
                if (coop::leftovers::Check(c.m_Actor, c.m_Id, c.m_Missing, Actors[c.m_Kind]) == coop::leftovers::Seen::Here) {
                    StopEffects(c);
                    coop::game::DeleteActor(c.m_Actor);
                } else
                    coop::leftovers::Add(c.m_Actor, c.m_Id, Actors[c.m_Kind]);
            }
            c = Copy {};
        }

        void EndFlight(Flight& f, std::uint64_t now) {
            if (f.m_Copy >= 0) {
                Copy& c = s_Copies[f.m_Copy];
                StopEffects(c);
                c.m_Flight = -1;
                c.m_SinceMs = now;
            }
            f = Flight {};
        }

        /* Partner weg, andere kaart of aan het laden. loaded : de acteurs zijn met de wereld verdwenen, niet meer aanraken. */
        void Clear(bool loaded) {
            int n = 0;
            for (int i = 0; i < MaxCopies; i++) {
                n += s_Copies[i].m_State != CopyState::None;
                if (loaded && s_Copies[i].m_State == CopyState::Alive)
                    s_Copies[i] = Copy {};
                else
                    RemoveCopy(i);
            }
            for (Flight& f : s_Flights)
                f = Flight {};
            for (std::uint32_t k = 0; k < KindCount; k++) {
                s_WantMs[k] = 0;
                s_RetryAt[k] = 0;
                if (s_Failures[k] < Refused)
                    s_Failures[k] = 0;
            }
            if (n != 0 && Log())
                Logging.Log("[botw-coop] pijl van de partner : %d kopieen opgeruimd (%s)", n, loaded ? "laden" : "partner is er niet");
        }

        Flight* FindFlight(std::uint32_t number) {
            for (Flight& f : s_Flights)
                if (f.m_Used && f.m_Number == number)
                    return &f;
            return nullptr;
        }

        /* De inslag die het langst geleden is ; kind < 0 : van elke soort. */
        Flight* OldestHit(int kind, std::uint64_t now) {
            Flight* best = nullptr;
            for (Flight& f : s_Flights)
                if (f.m_Used && f.m_Hit && now - f.m_HitMs > LoopMs && (kind < 0 || f.m_Kind == static_cast<std::uint32_t>(kind))
                    && (best == nullptr || f.m_HitMs < best->m_HitMs))
                    best = &f;
            return best;
        }

        void Receive(const Msg& m, const float (&player)[3], std::uint64_t now) {
            if (m.m_Phase == Ready) {
                if (Distance(m.m_Pos, player) > ShowRadius)
                    return;
                /* Hebben er twee dezelfde pijl, dan telt wie er het meest per schot heeft. */
                const bool other = s_WantMs[m.m_Kind] != 0 && now - s_WantMs[m.m_Kind] <= KeepMs && s_WantRow[m.m_Kind] != m.m_Row;
                s_WantMs[m.m_Kind] = now;
                if (other && m.m_Number < s_WantCount[m.m_Kind])
                    return;
                s_WantCount[m.m_Kind] = m.m_Number;
                s_WantRow[m.m_Kind] = m.m_Row;
                return;
            }
            const std::uint32_t number = FlightNumber(m.m_Row, m.m_Number);
            Flight* f = FindFlight(number);
            if (f != nullptr && (f->m_Kind != m.m_Kind || (f->m_Landing && m.m_Phase == Flying))) {
                EndFlight(*f, now);     /* zijn spel is opnieuw gestart en telt weer vanaf 1 */
                f = nullptr;
            }
            if (m.m_Phase == Flying) {
                if (f == nullptr) {
                    if (Distance(m.m_Pos, player) > ShowRadius)
                        return;
                    for (Flight& e : s_Flights)
                        if (!e.m_Used) {
                            f = &e;
                            break;
                        }
                    if (f == nullptr && (f = OldestHit(-1, now)) != nullptr)
                        EndFlight(*f, now);
                    if (f == nullptr)
                        return;
                    f->m_Used = true;
                    f->m_Kind = m.m_Kind;
                    f->m_Number = number;
                    f->m_Path.Start(m.m_Pos, m.m_Velocity, now);
                    if (now - s_WantMs[m.m_Kind] > KeepMs)
                        s_WantCount[m.m_Kind] = 1;
                    s_WantMs[m.m_Kind] = now;
                } else
                    f->m_Path.Push(m.m_Pos, m.m_Velocity, now);
                f->m_HeardMs = now;
            } else if (f != nullptr && m.m_Phase == Gone)
                EndFlight(*f, now);
            else if (f != nullptr && !f->m_Landing) {
                f->m_Landing = true;
                f->m_Dud = DudImpact(m.m_Kind, m.m_Velocity);
                f->m_HeardMs = now;
                f->m_Path.Land(m.m_Pos, now);
            }
        }

        bool Wanted(std::uint32_t kind, std::uint64_t now) { return s_WantMs[kind] != 0 && now - s_WantMs[kind] <= KeepMs; }

        int FreeCopies(std::uint32_t kind) {
            int n = 0;
            for (const Copy& c : s_Copies)
                n += c.m_State != CopyState::None && c.m_Kind == kind && c.m_Flight < 0;
            return n;
        }

        /* Genoeg kopieen klaarzetten : een aanvraag per beeld. */
        void FillPool(const float (&player)[3], std::uint64_t now) {
            for (std::uint32_t k = 0; k < KindCount; k++) {
                if (s_Failures[k] >= Refused || now < s_RetryAt[k])
                    continue;
                int need = Wanted(k, now) ? static_cast<int>(s_WantCount[k]) + SpareCopies : 0;
                need = need < MaxReady ? need : MaxReady;
                for (const Flight& f : s_Flights)
                    need += f.m_Used && f.m_Kind == k && f.m_Copy < 0;
                if (FreeCopies(k) >= (need < MaxCopies ? need : MaxCopies))
                    continue;
                int slot = -1;
                for (int i = 0; i < MaxCopies; i++)
                    if (s_Copies[i].m_State == CopyState::None)
                        slot = i;
                if (slot < 0) {
                    /* Vol : eerst een oude ingeslagen pijl, dan een kopie van een soort die niemand meer op de boog heeft. */
                    if (Flight* old = OldestHit(-1, now); old != nullptr)
                        EndFlight(*old, now);
                    for (int i = 0; i < MaxCopies && slot < 0; i++)
                        if (const Copy& c = s_Copies[i]; c.m_Flight < 0 && c.m_Kind != k && (!Wanted(c.m_Kind, now) || s_WantMs[c.m_Kind] < s_WantMs[k]))
                            slot = i;
                    if (slot < 0)
                        return;
                    RemoveCopy(slot);
                    return;     /* volgend beeld is er plaats */
                }
                Copy& c = s_Copies[slot];
                s_Handles[slot] = coop::game::ActorHandle {};
                if (coop::game::RequestCreateActor(Actors[k], player, s_Handles[slot])) {
                    c.m_State = CopyState::Requested;
                    c.m_Kind = k;
                    c.m_SinceMs = now;
                } else {
                    s_Failures[k] = Refused;
                    Logging.Log("[botw-coop] pijl van de partner : het spel weigert \"%s\" (oude mod-bestanden ?)", Actors[k]);
                }
                return;
            }
        }

        void Hide(std::uintptr_t actor, const float (&at)[3]) {
            float m[12] = {};
            for (int i = 0; i < 3; i++) {
                m[i * 5] = 0.001f;
                m[i * 4 + 3] = at[i];
            }
            coop::game::SetActorMtx(actor, m);
        }

        void UpdateCopy(int i, const float (&player)[3], std::uint64_t now) {
            Copy& c = s_Copies[i];
            if (c.m_State == CopyState::Requested) {
                const int status = coop::game::GetHandleStatus(s_Handles[i]);
                const std::uintptr_t actor = status == 2 ? coop::game::ReleaseAndWakeActor(s_Handles[i]) : 0;
                if (actor != 0) {
                    coop::leftovers::Forget(actor);
                    c.m_Actor = actor;
                    c.m_State = CopyState::Alive;
                    s_Failures[c.m_Kind] = 0;
                    if (Log())
                        Logging.Log("[botw-coop] pijl van de partner : %s GEMAAKT na %lu ms", Actors[c.m_Kind], now - c.m_SinceMs);
                    c.m_SinceMs = now;
                } else if (const bool failed = s_Handles[i].m_Failed || status == 3 || status == 5; failed || now - c.m_SinceMs > CreateMs) {
                    /* Status 1 is alleen traag (druk met laden) : dat telt niet mee, meteen opnieuw vragen. */
                    if (failed) {
                        s_Failures[c.m_Kind] += s_Failures[c.m_Kind] < 6;
                        s_RetryAt[c.m_Kind] = now + RetryMs * static_cast<std::uint64_t>(s_Failures[c.m_Kind]);
                    }
                    if (Log())
                        Logging.Log("[botw-coop] pijl van de partner : aanmaken van %s %s (status %d), nog een keer over %lu s", Actors[c.m_Kind],
                            failed ? "mislukt" : "duurt te lang", status, failed ? s_RetryAt[c.m_Kind] / 1000 - now / 1000 : 0ul);
                    RemoveCopy(i);
                }
                return;
            }
            if (c.m_State != CopyState::Alive)
                return;
            const auto seen = coop::leftovers::Check(c.m_Actor, c.m_Id, c.m_Missing, Actors[c.m_Kind]);
            if (seen == coop::leftovers::Seen::Gone)
                RemoveCopy(i);
            if (seen != coop::leftovers::Seen::Here)
                return;
            if (c.m_Flight < 0) {
                if (!Wanted(c.m_Kind, now) && now - c.m_SinceMs > EffectMs) {
                    RemoveCopy(i);
                    return;
                }
                Hide(c.m_Actor, player);
            }
        }

#ifdef COOP_TEST_KIT
        /* Hoeveel deeltjesbronnen het spel echt voor dit effect heeft lopen (xlink2-event, lijsten op +0x60 en +0x78). -1 : weg. */
        int Parts(const fx::Handle& handle, std::size_t list) {
            return fx::Alive(handle) && coop::game::CanReadMemory(handle.m_Effect + list, 4) ? *reinterpret_cast<const int*>(handle.m_Effect + list) : -1;
        }
#endif

        void ShowFlight(int index, std::uint64_t now) {
            Flight& f = s_Flights[index];
            if (!f.m_Used)
                return;
            if (!f.m_Landing && now - f.m_HeardMs > SilentMs) {
                EndFlight(f, now);
                return;
            }
            if (f.m_Copy < 0) {
                if (f.m_Hit || (f.m_Landing && now - f.m_HeardMs > LateMs)) {
                    if (!f.m_Hit && Log())
                        Logging.Log("[botw-coop] pijl van de partner : nr.%u %s niet getoond, geen kopie op tijd klaar", f.m_Number, Names[f.m_Kind]);
                    EndFlight(f, now);
                    return;
                }
                const auto take = [&] {
                    for (int i = 0; i < MaxCopies && f.m_Copy < 0; i++)
                        if (const Copy& c = s_Copies[i]; c.m_State == CopyState::Alive && c.m_Kind == f.m_Kind && c.m_Flight < 0 && c.m_Missing == 0)
                            f.m_Copy = i;
                };
                take();
                if (f.m_Copy < 0)
                    if (Flight* old = OldestHit(static_cast<int>(f.m_Kind), now); old != nullptr) {
                        EndFlight(*old, now);
                        take();
                    }
                if (f.m_Copy < 0)
                    return;
                s_Copies[f.m_Copy].m_Flight = index;
            }
            Copy& c = s_Copies[f.m_Copy];
            if (c.m_Missing != 0)
                return;     /* even niet in de lijst van het spel : niets op het acteur schrijven */
            float m[12];
            f.m_Path.Matrix(now, m);
            const std::uint32_t looks = f.m_Dud ? Normal : f.m_Kind;    /* niet ontploft : slaat in en blijft staan als een gewone pijl */
            const bool visible = !f.m_Hit || now - f.m_HitMs < ShowMs[looks];
            if (visible)
                coop::game::SetActorMtx(c.m_Actor, m);
            else
                Hide(c.m_Actor, { m[3], m[7], m[11] });

            if (!f.m_Hit && !f.m_Path.Landed(now)) {
                if (c.m_LoopMs == 0) {
                    fx::Emit(c.m_Actor, "Shoot", fx::Sound, c.m_Shoot);
                    if (Log())
                        Logging.Log("[botw-coop] pijl van de partner : nr.%u %s vliegt bij ons vanaf (%.1f, %.1f, %.1f)", f.m_Number,
                            Names[f.m_Kind], static_cast<double>(m[3]), static_cast<double>(m[7]), static_cast<double>(m[11]));
                } else if (now - c.m_LoopMs < 100)
                    return;
                c.m_LoopMs = now;
                if (!fx::Playing(c.m_Tail))
                    fx::Emit(c.m_Actor, Tails[f.m_Kind], fx::Visual, c.m_Tail);
                if (Heads[f.m_Kind].m_Name != nullptr && !fx::Playing(c.m_Head))
                    fx::Emit(c.m_Actor, Heads[f.m_Kind].m_Name, Heads[f.m_Kind].m_Part, c.m_Head);
                return;
            }
            if (!f.m_Hit) {
                /* Een kopie die net gemaakt is, heeft zijn effecten soms nog niet klaar : even opnieuw proberen. */
                const bool late = now - f.m_HeardMs >= LateMs;
#ifdef COOP_TEST_KIT
                if (!f.m_Dud && ByBomb(f.m_Kind, f.m_Number) && !(f.m_Blast = coop::bombs::StartBlast({ m[3], m[7], m[11] }, c.m_Actor)) && !late)
                    return;
#endif
                /* Zoals de gloed van de pijl op de boog (weapons.cpp) : op de effectgebruiker van een zichtbare acteur. */
                if (const auto user = f.m_Blast ? 0 : fx::EffectUser(c.m_Actor); user != 0) {
                    fx::Create(user, Hits[looks][0].m_Name, c.m_Hit[0].m_Visual);
                    if (c.m_Hit[0].m_Visual.m_Effect == 0 && !late)
                        return;
                }
                f.m_Hit = true;
                f.m_HitMs = now;
                fx::Stop(c.m_Tail);
                fx::Stop(c.m_Shoot);
                int visual = 0, sound = 0;
                const float at[12] = { 1, 0, 0, m[3] + m[2] * TipReach, 0, 1, 0, m[7] + m[6] * TipReach, 0, 0, 1, m[11] + m[10] * TipReach };
                for (int i = 0; i < HitEffects; i++)
                    if (const Effect& e = Hits[looks][i]; e.m_Name != nullptr && !f.m_Blast) {
                        fx::Emit(c.m_Actor, e.m_Name, i == 0 ? fx::Sound : e.m_Part, c.m_Hit[i]);
                        fx::Place(c.m_Hit[i], at);
                        visual += c.m_Hit[i].m_Visual.m_Effect != 0;
                        sound += c.m_Hit[i].m_Sound.m_Effect != 0;
                    }
                if (Log())
                    Logging.Log("[botw-coop] pijl van de partner : nr.%u %s slaat in op (%.1f, %.1f, %.1f), %d effect(en), %d geluid(en), eigen ontploffing : %s%s, %lu ms na de melding",
                        f.m_Number, Names[f.m_Kind], static_cast<double>(m[3]), static_cast<double>(m[7]), static_cast<double>(m[11]), visual, sound,
                        f.m_Blast ? "ja" : "nee", f.m_Dud ? ", te nat" : "", now - f.m_HeardMs);
            }
            const std::uint64_t since = now - f.m_HitMs;
            f.m_HitFrames++;
#ifdef COOP_TEST_KIT
            if (!f.m_Blast && (f.m_HitFrames == 5 || f.m_HitFrames == 15)) {
                const fx::Handle& hit = c.m_Hit[0].m_Visual;
                const bool alive = fx::Alive(hit) && coop::game::CanReadMemory(hit.m_Effect + 192, 196);
                const float* const at = alive ? reinterpret_cast<const float*>(hit.m_Effect + 192) : nullptr; /* eigen matrix van het effect */
                Logging.Log("[botw-coop] test pijl : nr.%u %s beeld %d na de inslag : effect leeft %d (delen %d+%d), vast %d op (%.1f, %.1f, %.1f), licht leeft %d (delen %d+%d)",
                    f.m_Number, Names[f.m_Kind], f.m_HitFrames, alive, Parts(hit, 0x70), Parts(hit, 0x88),
                    alive ? (*reinterpret_cast<const std::uint32_t*>(hit.m_Effect + 384) & 8) != 0 : 0, alive ? static_cast<double>(at[3]) : 0.0,
                    alive ? static_cast<double>(at[7]) : 0.0, alive ? static_cast<double>(at[11]) : 0.0, fx::Alive(c.m_Head.m_Visual),
                    Parts(c.m_Head.m_Visual, 0x70), Parts(c.m_Head.m_Visual, 0x88));
            }
#endif
            /* Het licht aan de punt blijft branden zolang de pijl er staat : dat volgt de acteur en is altijd te zien. */
            if (!visible)
                fx::Stop(c.m_Head);
            else if (f.m_Dud)
                fx::Stop(c.m_Head);     /* de lont is uit */
            else if (Heads[f.m_Kind].m_Name != nullptr && !fx::Playing(c.m_Head) && now - c.m_LoopMs >= 100) {
                c.m_LoopMs = now;
                fx::Emit(c.m_Actor, Heads[f.m_Kind].m_Name, fx::Visual, c.m_Head);
            }
            if (since > (ShowMs[looks] > EffectMs ? ShowMs[looks] : EffectMs))
                EndFlight(f, now);
        }

#ifdef COOP_TEST_KIT
        /* Manier 2 : bommen klaarzetten vanaf de eerste bompijl die erom vraagt ; vliegt er een, dan wachten ze daar vlak onder. */
        void PrepareBlasts(const float (&player)[3], std::uint64_t now) {
            float at[3] = { player[0], player[1] - ParkDepth, player[2] };
            for (const Flight& f : s_Flights)
                if (f.m_Used && !f.m_Hit && ByBomb(f.m_Kind, f.m_Number)) {
                    s_BlastMs = now;
                    float m[12];
                    f.m_Path.Matrix(now, m);
                    at[0] = m[3];
                    at[1] = (m[7] < player[1] ? m[7] : player[1]) - FollowDepth; /* ook als hij van een heuvel schiet */
                    at[2] = m[11];
                    break;
                }
            coop::bombs::PrepareBlasts(s_BlastMs != 0 && now - s_BlastMs < KeepMs ? static_cast<int>(MaxBlasts) : 0, at);
        }
#endif

        void ShowPartner(const float (&player)[3], const coop::session::SpatialScope& peerStage, std::uint64_t now) {
            Msg m;
            if (peerStage.m_PeerTrack == 0) {
                while (g_Incoming.Pop(m)) { }
                Clear(false);
#ifdef COOP_TEST_KIT
                coop::bombs::PrepareBlasts(0, player);
#endif
                return;
            }
            while (g_Incoming.Pop(m))
                if (m.m_Scope.Matches(peerStage))
                    Receive(m, player, now);
            for (int i = 0; i < MaxCopies; i++)
                UpdateCopy(i, player, now);
            for (int i = 0; i < MaxFlights; i++)
                ShowFlight(i, now);
            FillPool(player, now);
#ifdef COOP_TEST_KIT
            PrepareBlasts(player, now);
#endif
        }
    }

    void OnFrame() {
        const auto stage = coop::game::ReadLoadedStage();
        const std::uint64_t now = coop::clock::NowMs();
        if (stage.m_Revision == 0) {
            for (Track& t : s_Tracks)
                t = Track {};
            s_BowMs = s_ScanMs = 0;
            Clear(true);
            Msg dropped;
            while (g_Incoming.Pop(dropped)) { }
            return;
        }
        coop::game::PlayerState st;
        if (!coop::game::ReadPlayer(st) || st.m_PlayerActor == 0)
            return;
        if (Partners() || coop::minigame_archery::Watching())
            WatchOwn(st, stage.m_Revision, now);
        else {
            /* Niemand om het aan te melden. Later telt een pijl van nu niet alsnog als ingeslagen (met een haard erbij). */
            for (Track& t : s_Tracks)
                t = Track {};
            s_BowMs = s_ScanMs = 0;
        }
        ShowPartner(st.m_Pos, coop::players::WorldScope(stage), now);
    }

}
