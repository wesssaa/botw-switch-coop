#include "critters.hpp"

#include "clock.hpp"
#include "config.hpp"
#include "critter_rules.hpp"
#include "cutscene.hpp"
#include "enemy_life.hpp"
#include "game.hpp"
#include "log_budget.hpp"
#include "player_rows.hpp"
#include "players.hpp"
#include "session.hpp"

#include "lib.hpp"
#include <lib/log/logger_mgr.hpp>

#include <cmath>
#include <cstdio>
#include <cstring>
#include <iterator>

/* Zie critters.hpp. */
namespace coop::critters {

    namespace {
        namespace rules = coop::critter_rules;

        constexpr int           ScanEvery = 6;
        constexpr std::uint64_t VanishUs = 500000;  /* zo lang niet in de lijst = weg */
        constexpr std::uint64_t FreshUs = 1500000;  /* een verse kopie staat er soms nog niet in */
        constexpr std::uint64_t RetryUs = 2000000;
        constexpr std::uint64_t AgainUs = 15000000; /* kopie vanzelf verdwenen : zo lang wachten met een nieuwe */
        constexpr std::uint64_t ScopeGraceUs = 1000000; /* een mislukte lezing van de partner is nog geen vertrek */

        enum class Role : std::uint8_t {
            Free,
            Map,      /* kaartnummer : alleen kijken of het weggaat */
            Own,      /* los, van ons ; met nummer = gemeld */
            Paired,   /* ons eigen losse dier, gekoppeld aan dat van een ander (zijn nummer) */
            Creating, /* kopie aangevraagd */
            Copy,     /* kopie van dat van een ander */
            Leaving,  /* verwijderen gevraagd */
            Dead,     /* aanmaken mislukt : de eenheid is niet terug te geven, plek blijft bezet (zie night_enemies.cpp) */
        };

        struct Mob {
            Role           m_Role = Role::Free;
            bool           m_Created = false; /* door ons gemaakt : wij ruimen het ook op */
            bool           m_Quiet = false;   /* bij de ander is het weg, hier mocht het blijven : niet meer melden of koppelen */
            bool           m_Hurt = false;    /* leven zien dalen, en dat kan onze klap zijn (rules::CountsAsHit) */
            std::uintptr_t m_Actor = 0;
            std::uint32_t  m_Id = 0;
            coop::game::ActorHandle m_Handle; /* de tabel is statisch : het spel onthoudt dit adres */
            char           m_Name[32] = {};
            std::uint32_t  m_Number = 0;      /* kunstnummer, of bij Map het kaartnummer */
            int            m_Life = -1;       /* -1 = niet gelezen */
            float          m_Pos[3] = {};
            float          m_Dist = 1e9f;     /* tot onze speler, bij de laatste keer gezien */
            float          m_Speed = 0.0f;
            std::uint64_t  m_SinceUs = 0, m_SeenUs = 0, m_SentUs = 0, m_RetryUs = 0;
            std::uint64_t  m_MadeUs = 0, m_FellUs = 0; /* kopie gemaakt ; laatst zien vallen ; 0 = nooit */
        };
        constexpr int MaxMobs = 96;
        Mob s_Mobs[MaxMobs];

        /* Los dier dat een ander meldt. */
        struct Remote {
            std::uint32_t m_Number = 0;
            char          m_Name[32] = {};
            float         m_Pos[3] = {};
            std::uint64_t m_FirstUs = 0, m_LastUs = 0, m_NotBeforeUs = 0;
            int           m_Vanished = 0;
            bool          m_Done = false; /* hier klaar : geen kopie meer */
        };
        Remote s_Remotes[3 * rules::MaxAnnounced];

        /* Gevangen of weggevlucht : drie keer sturen, en nog eens als de eigenaar het daarna toch blijft melden. */
        struct Farewell {
            std::uint32_t m_Number = 0;
            unsigned      m_State = 0;
            char          m_Name[32] = {};
            float         m_Pos[3] = {};
            int           m_Left = 0;
            std::uint64_t m_NextUs = 0, m_AtUs = 0;
        };
        Farewell s_Farewells[24];

        std::uint64_t s_Frames = 0, s_NowUs = 0, s_StageRevision = 0, s_KnownTrack = 0, s_ScopeOkUs = 0;
        coop::session::SpatialScope s_Scope;
        std::uint32_t s_Serial = 0;
        float s_PlayerPos[3] = {};
        coop::log_budget::Budget s_Logs { 200 };

        /* Tellers voor de vaste regel in het logboek ; die komt ook als er niets gebeurt, anders lijkt stilte op een fout. */
#ifdef COOP_REMOTE_PAD
        constexpr std::uint64_t ReportUs = 5000000;
#else
        constexpr std::uint64_t ReportUs = 60000000;
#endif
        struct Totals {
            int m_SeenMap, m_SeenLoose, m_Told, m_Farewells, m_Heard, m_Paired, m_Copied, m_Taken, m_Full;
        };
        Totals s_Totals {};
        std::uint64_t s_ReportUs = 0;

        /* Kaartdieren die hier weg moesten van een ander : maakt het spel ze meteen opnieuw ? Alleen voor het logboek. */
        struct Taken {
            std::uint32_t m_Number;
            std::uint64_t m_AtUs;
        };
        Taken s_Taken[8] {};
        int s_TakenNext = 0;

        float Distance(const float a[3], const float b[3]) {
            const float dx = a[0] - b[0], dy = a[1] - b[1], dz = a[2] - b[2];
            return std::sqrt(dx * dx + dy * dy + dz * dz);
        }

        void LogMob(const Mob& m, const char* what) {
            if (s_Logs.Allow())
                Logging.Log("[botw-coop] klein dier : %s %08x %s, op %.0f m, leven %d%s", m.m_Name, m.m_Number, what,
                    static_cast<double>(Distance(m.m_Pos, s_PlayerPos)), m.m_Life, m.m_Hurt ? " (hier geraakt)" : "");
        }

        bool HasActor(const Mob& m) {
            return m.m_Role == Role::Map || m.m_Role == Role::Own || m.m_Role == Role::Paired || m.m_Role == Role::Copy;
        }

        /* Leven 0 telt alleen als we het door een klap zagen dalen : of elk insect een leven heeft is niet gemeten, en een kopie die
           bij het neerzetten doodvalt mag het dier van de ander niet meenemen. */
        bool Dying(const Mob& m) { return m.m_Life == 0 && m.m_Hurt; }

        bool SameActor(const Mob& m) {
            const std::uint32_t id = coop::game::GetActorId(m.m_Actor);
            return m.m_Id != 0 && id != 0 ? id == m.m_Id : std::strcmp(coop::game::GetActorName(m.m_Actor), m.m_Name) == 0;
        }

        bool Listed(const Mob& m) { return m.m_Actor != 0 && coop::game::IsActorListed(m.m_Actor) && SameActor(m); }

        Mob* FreeMob() {
            for (Mob& m : s_Mobs)
                if (m.m_Role == Role::Free)
                    return &m;
            return nullptr;
        }

        /* Los dier met dit kunstnummer. Een kaartnummer kan toevallig gelijk zijn : dat telt hier niet. */
        Mob* LooseByNumber(std::uint32_t number) {
            for (Mob& m : s_Mobs)
                if (number != 0 && m.m_Number == number && m.m_Role != Role::Map && (HasActor(m) || m.m_Role == Role::Creating))
                    return &m;
            return nullptr;
        }

        Remote* FindRemote(std::uint32_t number) {
            for (Remote& r : s_Remotes)
                if (number != 0 && r.m_Number == number)
                    return &r;
            return nullptr;
        }

        bool Send(std::uint32_t number, const char (&name)[32], unsigned state, const float pos[3]) {
            if (s_Scope.m_PeerTrack == 0)
                return false;
            Msg msg;
            msg.m_Number = number;
            msg.m_State = state;
            std::memcpy(msg.m_Name, name, sizeof(msg.m_Name));
            std::memcpy(msg.m_Pos, pos, sizeof(msg.m_Pos));
            msg.m_Scope = s_Scope;
            msg.m_TimeMs = coop::clock::NowMs();
            return g_Outgoing.Push(msg);
        }

        void SayGoodbye(const Mob& m, unsigned state) {
            if (s_Scope.m_PeerTrack == 0)
                return; /* niemand bij ons in de wereld */
            Farewell* f = &s_Farewells[0];
            for (Farewell& other : s_Farewells)
                if (other.m_AtUs < f->m_AtUs)
                    f = &other; /* vrij, of de oudste */
            s_Totals.m_Farewells++;
            *f = Farewell {};
            f->m_Number = m.m_Number;
            f->m_State = state;
            std::memcpy(f->m_Name, m.m_Name, sizeof(f->m_Name));
            std::memcpy(f->m_Pos, m.m_Pos, sizeof(f->m_Pos));
            f->m_Left = 3;
            f->m_AtUs = s_NowUs;
        }

        void SendFarewells() {
            for (Farewell& f : s_Farewells)
                if (f.m_Left > 0 && s_NowUs >= f.m_NextUs && Send(f.m_Number, f.m_Name, f.m_State, f.m_Pos)) {
                    f.m_Left--;
                    f.m_NextUs = s_NowUs + 1000000;
                }
        }

        /* Weghalen. De plek komt pas vrij als het echt uit de lijst is : anders ziet de scan het als een nieuw dier. */
        void Remove(Mob& m, const char* why) {
            LogMob(m, why);
            if (m.m_Role == Role::Creating) {
                coop::game::CancelActorRequest(m.m_Handle);
                m = Mob {};
                return;
            }
            if (m.m_Role == Role::Map)
                s_Taken[s_TakenNext++ % std::size(s_Taken)] = { m.m_Number, s_NowUs };
            if (!Listed(m)) { /* het adres van een vrijgegeven acteur nooit gebruiken */
                m = Mob {};
                return;
            }
            m.m_Role = Role::Leaving;
            m.m_RetryUs = s_NowUs + RetryUs;
            if (coop::game::GetActorState(m.m_Actor) != 3)
                coop::game::DeleteActor(m.m_Actor);
        }

        void MakeOwn(Mob& m) {
            m.m_Role = Role::Own;
            m.m_Number = 0;
            m.m_SentUs = 0;
            m.m_SinceUs = s_NowUs;
        }

        /* ---- Lijst van het spel ---- */

        void See(Mob& m, const coop::game::ActorInfo& info) {
            if (m.m_SeenUs != 0 && s_NowUs > m.m_SeenUs) {
                const float perSecond = 1e6f / static_cast<float>(s_NowUs - m.m_SeenUs);
                m.m_Speed = Distance(m.m_Pos, info.m_Pos) * perSecond;
                if ((m.m_Pos[1] - info.m_Pos[1]) * perSecond > rules::FallSpeed)
                    m.m_FellUs = s_NowUs;
            }
            std::memcpy(m.m_Pos, info.m_Pos, sizeof(m.m_Pos));
            m.m_Dist = Distance(m.m_Pos, s_PlayerPos);
            m.m_SeenUs = s_NowUs;
            int life = 0;
            if (coop::game::GetActorLifeValue(m.m_Actor, life)) {
                const int before = m.m_Life;
                m.m_Life = life < 0 ? 0 : life;
                if (before > 0 && life < before) {
                    const bool hit = rules::CountsAsHit(m.m_Name, m.m_MadeUs != 0 ? s_NowUs - m.m_MadeUs : ~0ull,
                        m.m_FellUs != 0 ? s_NowUs - m.m_FellUs : ~0ull);
                    m.m_Hurt |= hit;
                    char what[80];
                    std::snprintf(what, sizeof(what), "leven %d -> %d, %s", before, m.m_Life, hit ? "geldt als onze klap" : "geldt niet als klap (net gemaakt of gevallen)");
                    LogMob(m, what);
                }
            }
        }

        bool OnActor(const coop::game::ActorInfo& info, void*) {
            const int state = coop::game::GetActorState(info.m_Actor);
            if (state == 3)
                return false; /* wordt al verwijderd */
            Mob* free = nullptr;
            for (Mob& m : s_Mobs) {
                if (free == nullptr && m.m_Role == Role::Free)
                    free = &m;
                if (m.m_Role == Role::Free || m.m_Actor != info.m_Actor)
                    continue;
                if (m.m_Id == 0 && m.m_Role == Role::Copy)
                    m.m_Id = coop::game::GetActorId(m.m_Actor); /* nu pas leesbaar */
                if (!SameActor(m))
                    continue;
                See(m, info);
                if (m.m_Role == Role::Leaving && s_NowUs >= m.m_RetryUs) {
                    m.m_RetryUs = s_NowUs + RetryUs;
                    coop::game::DeleteActor(m.m_Actor);
                }
                return false;
            }
            /* Status niet 1 : ook een kopie in aanmaak, die slaapt tot ReleaseAndWakeActor. */
            if (state != 1 || std::strlen(info.m_Name) >= sizeof(Mob::m_Name) || !rules::Follows(info.m_Name, info.m_HashId)
                || (info.m_HashId != 0 && Distance(info.m_Pos, s_PlayerPos) >= rules::FleeRadius)) /* te ver om er iets over te zeggen */
                return false;
            if (free == nullptr) {
                s_Totals.m_Full++;
                return false;
            }
            free->m_Role = info.m_HashId != 0 ? Role::Map : Role::Own;
            free->m_Number = info.m_HashId;
            free->m_Actor = info.m_Actor;
            free->m_Id = coop::game::GetActorId(info.m_Actor);
            std::strncpy(free->m_Name, info.m_Name, sizeof(free->m_Name) - 1);
            free->m_SinceUs = s_NowUs;
            See(*free, info);
            (info.m_HashId != 0 ? s_Totals.m_SeenMap : s_Totals.m_SeenLoose)++;
            for (Taken& gone : s_Taken)
                if (info.m_HashId != 0 && gone.m_Number == info.m_HashId) {
                    if (s_NowUs - gone.m_AtUs < 60000000)
                        LogMob(*free, "was weg en staat er opnieuw");
                    gone = {};
                }
            return false;
        }

        bool Vanished(const Mob& m) {
            return (HasActor(m) || m.m_Role == Role::Leaving)
                && s_NowUs - m.m_SeenUs >= (m.m_Role == Role::Copy && m.m_Dist > 1e8f ? FreshUs : VanishUs);
        }

        void OnGone(Mob& m, bool many, bool busy) {
            const bool map = m.m_Role == Role::Map;
            const auto end = rules::Ended(m.m_Name, m.m_Dist, m.m_Speed, Dying(m), m.m_SeenUs - m.m_SinceUs, many, busy);
            if (m.m_Number != 0 && !m.m_Quiet && end != rules::Unloaded) {
                LogMob(m, end == rules::Caught ? "hier gevangen of gedood" : "hier weggevlucht");
                SayGoodbye(m, !map ? end : end == rules::Caught ? rules::MapCaught : rules::MapFled);
            } else if (m.m_Number != 0 && m.m_Role == Role::Own) {
                Send(m.m_Number, m.m_Name, rules::Unloaded, m.m_Pos);
            } else if (m.m_Created) {
                LogMob(m, "kopie vanzelf verdwenen (opgeruimd, verdronken of doodgevallen)");
            }
            if (Remote* r = map ? nullptr : FindRemote(m.m_Number)) {
                r->m_Done = end != rules::Unloaded || (m.m_Created && ++r->m_Vanished >= 2);
                r->m_NotBeforeUs = s_NowUs + AgainUs;
            }
            m = Mob {};
        }

        void Scan() {
            coop::game::ForEachNamedActor(rules::Watched, OnActor, nullptr);
            if (!coop::game::ActorListComplete())
                return;
            int gone = 0;
            for (const Mob& m : s_Mobs)
                gone += m.m_Role != Role::Leaving && Vanished(m);
            const bool busy = gone > 0 && coop::cutscene::IsEventActive();
            for (Mob& m : s_Mobs) {
                if (Vanished(m)) {
                    if (m.m_Role == Role::Leaving) {
                        LogMob(m, "is hier weg");
                        m = Mob {};
                    } else
                        OnGone(m, gone >= rules::MassVanish, busy);
                } else if (m.m_Created && HasActor(m) && m.m_SeenUs == s_NowUs && m.m_Dist > rules::KeepRadius) {
                    if (m.m_Role == Role::Own && m.m_Number != 0)
                        Send(m.m_Number, m.m_Name, rules::Unloaded, m.m_Pos);
                    Remove(m, "te ver weg, kopie weg");
                }
            }
        }

        /* ---- Berichten ---- */

        /* Bij de ander is het weg. */
        void Take(Mob& m, bool caught) {
            if (Dying(m)) {
                LogMob(m, "weg bij de partner, sterft hier zelf al");
                return; /* met eigen buit */
            }
            if (m.m_Role == Role::Creating || rules::MayTake(m.m_Name, caught, m.m_Dist, m.m_Hurt)) {
                s_Totals.m_Taken++;
                Remove(m, caught ? "door de partner gevangen of gedood, hier ook weg" : "bij de partner weggevlucht, hier ook weg");
                return;
            }
            LogMob(m, "weg bij de partner, blijft hier (te dichtbij of hier geraakt)");
            if (m.m_Role != Role::Map)
                MakeOwn(m);
            m.m_Quiet = true;
        }

        /* De eigenaar heeft het niet meer geladen : ons dier blijft, en is van ons. */
        void OwnerLeft(Remote& r) {
            if (Mob* m = LooseByNumber(r.m_Number)) {
                if (m->m_Role == Role::Creating)
                    Remove(*m, "niet meer gemeld, kopie afgezegd");
                else {
                    LogMob(*m, "niet meer gemeld door de partner, is nu van ons");
                    MakeOwn(*m);
                }
            }
            r = Remote {};
        }

        void Handle(const Msg& msg) {
            s_Totals.m_Heard++;
            if (rules::IsMap(msg.m_State)) {
                for (Mob& m : s_Mobs)
                    if (m.m_Role == Role::Map && m.m_Number == msg.m_Number && !m.m_Quiet && std::strcmp(m.m_Name, msg.m_Name) == 0) {
                        Take(m, msg.m_State == rules::MapCaught);
                        return;
                    }
                return;
            }
            Remote* r = FindRemote(msg.m_Number);
            if (msg.m_State == rules::Caught || msg.m_State == rules::Fled) {
                Mob* m = LooseByNumber(msg.m_Number);
                if (m != nullptr && std::strcmp(m->m_Name, msg.m_Name) == 0)
                    Take(*m, msg.m_State == rules::Caught);
                else if (r != nullptr && s_Logs.Allow())
                    Logging.Log("[botw-coop] klein dier : %s %08x weg bij de partner, staat hier niet", msg.m_Name, msg.m_Number);
                if (r != nullptr)
                    *r = Remote {};
                return;
            }
            if (rules::OwnerOf(msg.m_Number) == coop::session::g_LocalId)
                return;
            if (msg.m_State == rules::Unloaded) {
                if (r != nullptr)
                    OwnerLeft(*r);
                return;
            }
            for (Farewell& f : s_Farewells)
                if (f.m_Number == msg.m_Number && !rules::IsMap(f.m_State)) {
                    if (f.m_Left == 0 && s_NowUs >= f.m_NextUs + RetryUs)
                        f.m_Left = 1; /* de eigenaar heeft het niet gehoord */
                    return;
                }
            if (r == nullptr) {
                for (Remote& free : s_Remotes)
                    if (r == nullptr && free.m_Number == 0)
                        r = &free;
                if (r == nullptr)
                    return;
                *r = Remote {};
                r->m_Number = msg.m_Number;
                r->m_FirstUs = s_NowUs;
                std::memcpy(r->m_Name, msg.m_Name, sizeof(r->m_Name));
            } else if (std::strcmp(r->m_Name, msg.m_Name) != 0) {
                return;
            }
            std::memcpy(r->m_Pos, msg.m_Pos, sizeof(r->m_Pos));
            r->m_LastUs = s_NowUs;
        }

        /* ---- Koppelen, kopieren, melden ---- */

        bool TryPair(const Remote& r) {
            Mob* best = nullptr;
            float bestD = rules::PairRadius;
            for (Mob& m : s_Mobs) {
                if (m.m_Role != Role::Own || m.m_Number != 0 || m.m_Quiet || Dying(m) || m.m_SeenUs != s_NowUs
                    || std::strcmp(m.m_Name, r.m_Name) != 0)
                    continue;
                if (const float d = Distance(m.m_Pos, r.m_Pos); d < bestD) {
                    best = &m;
                    bestD = d;
                }
            }
            if (best == nullptr)
                return false;
            best->m_Role = Role::Paired;
            best->m_Number = r.m_Number;
            s_Totals.m_Paired++;
            LogMob(*best, "gekoppeld aan dat van de partner");
            return true;
        }

        void Create(Remote& r) {
            int copies = 0;
            for (const Mob& m : s_Mobs)
                copies += m.m_Created; /* een mislukte telt mee : zo blijft het nooit proberen */
            Mob* m = copies < rules::MaxCopies ? FreeMob() : nullptr;
            if (m == nullptr)
                return;
            if (!coop::game::RequestCreateActor(r.m_Name, r.m_Pos, m->m_Handle)) {
                /* Heeft het spel de aanvraag toch al aan de plek gehangen, dan die plek niet hergebruiken. */
                if (m->m_Handle.m_Unit != 0) {
                    m->m_Role = Role::Dead;
                    m->m_Created = true;
                } else {
                    *m = Mob {};
                }
                r.m_Done = true;
                return;
            }
            m->m_Role = Role::Creating;
            m->m_Created = true;
            m->m_Number = r.m_Number;
            m->m_SinceUs = s_NowUs;
            std::memcpy(m->m_Name, r.m_Name, sizeof(m->m_Name));
            std::memcpy(m->m_Pos, r.m_Pos, sizeof(m->m_Pos));
            LogMob(*m, "kopie aangevraagd");
        }

        void PollCreating() {
            for (Mob& m : s_Mobs) {
                if (m.m_Role != Role::Creating)
                    continue;
                const int status = coop::game::GetHandleStatus(m.m_Handle);
                if (status == 2) {
                    if (const std::uintptr_t actor = coop::game::ReleaseAndWakeActor(m.m_Handle); actor != 0) {
                        m.m_Role = Role::Copy;
                        m.m_Actor = actor;
                        m.m_Id = coop::game::GetActorId(actor);
                        m.m_SinceUs = m.m_SeenUs = m.m_MadeUs = s_NowUs;
                        s_Totals.m_Copied++;
                        LogMob(m, "kopie staat er");
                        continue;
                    }
                }
                if (status == 2 || m.m_Handle.m_Failed || status == 3 || status == 5) {
                    LogMob(m, "kopie MISLUKT");
                    if (Remote* r = FindRemote(m.m_Number))
                        r->m_Done = true;
                    m.m_Number = 0;
                    m.m_Role = Role::Dead;
                }
            }
        }

        void UpdateRemotes() {
            Remote* want = nullptr; /* een kopie per ronde, de dichtstbijzijnde eerst */
            float wantD = rules::CreateRadius;
            for (Remote& r : s_Remotes) {
                if (r.m_Number == 0)
                    continue;
                if (s_NowUs - r.m_LastUs > rules::SilenceUs) {
                    OwnerLeft(r);
                    continue;
                }
                if (r.m_Done || LooseByNumber(r.m_Number) != nullptr || TryPair(r))
                    continue;
                const float d = Distance(r.m_Pos, s_PlayerPos);
                if (d >= rules::CreateRadius) {
                    r.m_FirstUs = s_NowUs; /* het wachten begint pas als wij in de buurt zijn */
                } else if (d > rules::CreateNear && d < wantD && s_NowUs - r.m_FirstUs >= rules::CreateWaitUs
                           && s_NowUs >= r.m_NotBeforeUs) {
                    want = &r;
                    wantD = d;
                }
            }
            if (want != nullptr && !coop::cutscene::IsEventActive())
                Create(*want);
        }

        /* Plekken van de anderen in deze scene. */
        int Others(const coop::game::LoadedStage& stage, float (&out)[4][3]) {
            int n = 0;
            if (coop::players::Many()) {
                coop::players::Spot spot;
                for (int i = 0; i < coop::players::Max && n < 4; i++)
                    if (coop::players::g_Table.SpotAt(i, stage.m_Key, coop::clock::NowMs(), spot))
                        std::memcpy(out[n++], spot.m_Pos, sizeof(spot.m_Pos));
                return n;
            }
            coop::session::Sample prev, last;
            std::uint64_t updates = 0;
            if (!coop::session::g_Remote.Snapshot(prev, last, updates))
                return 0;
            for (int k = 0; k < 3; k++)
                out[0][k] = last.m_Mtx[4 * k + 3];
            return 1;
        }

        std::uint32_t NewNumber() {
            if (s_Serial == 0) /* na een herstart van het spel niet dezelfde nummers */
                s_Serial = static_cast<std::uint32_t>((s_NowUs * 2654435761u) >> 8);
            do
                s_Serial = (s_Serial + 1) & 0xffffffu;
            while (s_Serial == 0);
            return rules::MakeNumber(coop::session::g_LocalId, s_Serial);
        }

        void AnnounceOwn(const coop::game::LoadedStage& stage, std::uint64_t waitUs) {
            float others[4][3];
            const int n = Others(stage, others);
            int announced = 0;
            for (Mob& m : s_Mobs) {
                if (m.m_Role != Role::Own || m.m_Number == 0)
                    continue;
                /* Lang niet gemeld (niemand dichtbij), of wij kregen een ander spelernummer : opnieuw beginnen. */
                if (s_NowUs - m.m_SentUs > rules::SilenceUs || rules::OwnerOf(m.m_Number) != coop::session::g_LocalId)
                    MakeOwn(m);
                else
                    announced++;
            }
            for (Mob& m : s_Mobs) {
                if (m.m_Role != Role::Own || m.m_Quiet || Dying(m) || m.m_SeenUs != s_NowUs)
                    continue;
                bool near = false;
                for (int i = 0; i < n && !near; i++)
                    near = Distance(m.m_Pos, others[i]) < rules::AnnounceRadius;
                if (!near) {
                    if (m.m_Number == 0)
                        m.m_SinceUs = s_NowUs; /* het wachten begint pas als er iemand bij is */
                    continue;
                }
                if (m.m_Number == 0) {
                    if (announced >= rules::MaxAnnounced || s_NowUs - m.m_SinceUs < waitUs)
                        continue;
                    const std::uint32_t number = NewNumber();
                    if (!Send(number, m.m_Name, rules::Here, m.m_Pos))
                        return; /* wachtrij vol : straks opnieuw */
                    m.m_Number = number;
                    m.m_SentUs = s_NowUs;
                    announced++;
                    s_Totals.m_Told++;
                    LogMob(m, "gemeld aan de anderen");
                } else if (s_NowUs - m.m_SentUs >= rules::AnnounceUs && Send(m.m_Number, m.m_Name, rules::Here, m.m_Pos)) {
                    m.m_SentUs = s_NowUs;
                }
            }
        }

        /* Vaste regel : wat er nu geladen is, en wat er sinds de vorige regel gebeurde. Het dichtstbijzijnde kaartdier staat erbij
           met nummer en plek (tools/klein26.sh laat een nepspeler dat vangen). */
        void Report(const coop::game::LoadedStage& stage) {
            if (s_NowUs - s_ReportUs < ReportUs)
                return;
            s_ReportUs = s_NowUs;
            int map = 0, loose = 0, copies = 0;
            const Mob* close = nullptr;
            for (const Mob& m : s_Mobs) {
                if (!HasActor(m))
                    continue;
                map += m.m_Role == Role::Map;
                copies += m.m_Role == Role::Copy;
                loose += m.m_Role == Role::Own || m.m_Role == Role::Paired;
                if (m.m_Role == Role::Map && !m.m_Quiet && m.m_SeenUs == s_NowUs && m.m_Dist > 3.0f && (close == nullptr || m.m_Dist < close->m_Dist))
                    close = &m;
            }
            float others[4][3];
            const Totals& t = s_Totals;
            Logging.Log("[botw-coop] kleine dieren : nu %d met kaartnummer, %d los, %d kopie ; erbij %d en %d, gemeld %d, afscheid %d, gehoord %d, "
                "gekoppeld %d, gekopieerd %d, weggehaald %d, geen plek %d ; %d anderen hier",
                map, loose, copies, t.m_SeenMap, t.m_SeenLoose, t.m_Told, t.m_Farewells, t.m_Heard, t.m_Paired, t.m_Copied, t.m_Taken,
                t.m_Full, s_Scope.m_PeerTrack != 0 ? Others(stage, others) : 0);
            if (close != nullptr)
                Logging.Log("[botw-coop] kleine dieren : dichtstbij %s %08x op %.1f %.1f %.1f, %.0f m", close->m_Name, close->m_Number,
                    static_cast<double>(close->m_Pos[0]), static_cast<double>(close->m_Pos[1]), static_cast<double>(close->m_Pos[2]),
                    static_cast<double>(close->m_Dist));
            s_Totals = {};
        }

        /* Alles van de anderen loslaten ; komen ze terug, dan koppelt TryPair opnieuw. */
        void LetGo() {
            for (Mob& m : s_Mobs) {
                if (m.m_Role == Role::Creating)
                    Remove(m, "partner weg of wereld aan het laden, kopie afgezegd");
                else if (m.m_Role == Role::Paired || m.m_Role == Role::Copy)
                    MakeOwn(m);
            }
            for (Remote& r : s_Remotes)
                r = Remote {};
        }

        /* Begin (ready onwaar) en einde van het laden. Wat er daarna niet meer staat is niet gevangen, alleen opgeruimd. */
        void OnWorldChange(bool ready) {
            LetGo();
            for (Farewell& f : s_Farewells)
                f = Farewell {};
            if (!ready)
                return;
            for (Mob& m : s_Mobs) {
                if (!HasActor(m) && m.m_Role != Role::Leaving)
                    continue;
                if (!Listed(m))
                    m = Mob {};
                else
                    m.m_SeenUs = m.m_SinceUs = s_NowUs;
            }
        }

        void UpdateScope(const coop::game::LoadedStage& stage) {
            if (stage.m_Revision != s_StageRevision) {
                s_StageRevision = stage.m_Revision;
                OnWorldChange(stage.m_Revision != 0);
            }
            s_Scope = coop::players::WorldScope(stage);
            if (s_Scope.m_PeerTrack != 0)
                s_ScopeOkUs = s_NowUs;
            if (stage.m_Revision == 0 || s_Scope.m_PeerTrack == s_KnownTrack
                || (s_Scope.m_PeerTrack == 0 && s_NowUs - s_ScopeOkUs < ScopeGraceUs))
                return;
            /* Met meer spelers kan de maat wisselen terwijl iedereen er nog is ; wie echt weg is valt vanzelf stil. */
            const bool swapped = s_KnownTrack != 0 && s_Scope.m_PeerTrack != 0 && coop::players::Many();
            s_KnownTrack = s_Scope.m_PeerTrack;
            if (!swapped)
                LetGo();
        }
    }

    void OnFrame() {
        if (!coop::config::g_Critters)
            return;
        s_Frames++;
        s_NowUs = coop::clock::NowUs();
        const auto stage = coop::game::ReadLoadedStage();
        UpdateScope(stage);
        coop::game::PlayerState player;
        const bool ready = stage.m_Revision != 0 && std::strcmp(stage.m_Key, "MainField") == 0 && coop::game::ReadPlayer(player)
            && player.m_PlayerActor != 0;
        if (ready)
            std::memcpy(s_PlayerPos, player.m_Pos, sizeof(s_PlayerPos));
        Msg msg;
        while (g_Incoming.Pop(msg))
            if (ready && msg.m_Scope.Matches(s_Scope))
                Handle(msg);
        if (!ready)
            return;
        PollCreating();
        if (s_Frames % ScanEvery != 0 || coop::enemy_life::WorldStopped())
            return;
        Scan();
        Report(stage);
        const int localId = coop::session::g_LocalId;
        if (s_Scope.m_PeerTrack == 0 || localId <= 0 || localId > 255)
            return;
        /* Op volgorde van nummer : de eerste meldt meteen, de volgende koppelt eerst en meldt dan de rest. */
        const int before = coop::players::Many() ? coop::players::Before(localId) : coop::session::g_Remote.Id() < localId ? 1 : 0;
        UpdateRemotes();
        SendFarewells();
        AnnounceOwn(stage, static_cast<std::uint64_t>(before) * rules::PairWindowUs);
    }

}
