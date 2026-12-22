#include "night_enemies.hpp"

#include "clock.hpp"
#include "config.hpp"
#include "enemy_life.hpp"
#include "night_rules.hpp"
#include "session.hpp"

#include "lib.hpp"
#include <lib/log/logger_mgr.hpp>

#include <cmath>
#include <cstring>

/* Zie night_enemies.hpp. */
namespace coop::night_enemies {

    namespace {
        namespace rules = coop::night_rules;

        constexpr int           ScanEvery = 3;
        constexpr std::uint64_t VanishUs = 300000;      /* zo lang niet in de lijst = weg */
        constexpr std::uint64_t FreshUs = 1000000;      /* een verse kopie staat er soms nog niet in (leftovers::MissingFrames) */
        constexpr std::uint64_t RetryUs = 2000000;      /* verwijderen nog eens vragen */
        constexpr std::uint64_t ScopeGraceUs = 1000000; /* een mislukte lezing van de partner is nog geen vertrek */
        constexpr std::uint64_t SlowCreateUs = 10000000;
        constexpr std::uint64_t DyingUs = 10000000;     /* zo lang mag een vijand met leven 0 hier zelf uitsterven */
        constexpr std::uint64_t AgainUs = 10000000;     /* kopie vanzelf verdwenen : zo lang wachten met een nieuwe */
        constexpr int           MaxVanished = 3;        /* zo vaak vlakbij verdwenen : het spel wil hem hier niet */

        enum class Role : std::uint8_t {
            Free,
            Own,      /* door ons spel gemaakt ; met nummer = gemeld aan de partner */
            Paired,   /* door ons spel gemaakt, gekoppeld aan die van de partner (zijn nummer) */
            Creating, /* kopie aangevraagd */
            Copy,     /* kopie van die van de partner */
            Leaving,  /* verwijderen gevraagd, staat misschien nog even in de lijst */
            Dead,     /* aanmaken mislukt : de eenheid is niet terug te geven (zie fire.cpp), plek blijft bezet */
        };

        struct Mob {
            Role           m_Role = Role::Free;
            bool           m_Created = false;  /* door ons aangevraagd : telt mee voor MaxCopies */
            bool           m_LifeSet = false;  /* leven van de partner overgenomen */
            bool           m_SlowLogged = false;
            std::uintptr_t m_Actor = 0;
            std::uint32_t  m_Id = 0;           /* volgnummer van de acteur : zo valt een hergebruikt adres op */
            coop::game::ActorHandle m_Handle;  /* de tabel is statisch : het spel onthoudt dit adres */
            char           m_Name[48] = {};
            std::uint32_t  m_Number = 0;
            std::uint32_t  m_Was = 0;          /* losgelaten bij een onderbreking : was gekoppeld aan dit nummer */
            int            m_LastLife = -1;    /* -1 = nog niet gelezen */
            float          m_Pos[3] = {};
            std::uint64_t  m_SinceUs = 0;
            std::uint64_t  m_SeenUs = 0;
            std::uint64_t  m_SentUs = 0;
            std::uint64_t  m_RetryUs = 0;
        };
        constexpr int MaxMobs = 32;
        Mob s_Mobs[MaxMobs];

        /* Vijand die de partner meldt. */
        struct Remote {
            std::uint32_t m_Number = 0;
            char          m_Name[48] = {};
            int           m_Life = 0;
            float         m_Mtx[12] = {};
            std::uint64_t m_FirstUs = 0, m_LastUs = 0;
            bool          m_Done = false;     /* hier klaar : niet nog eens maken */
            std::uint64_t m_NotBeforeUs = 0;  /* eerder geen nieuwe kopie */
            int           m_Vanished = 0;     /* zo vaak verdween onze kopie vanzelf */
        };
        constexpr int MaxRemotes = 24;
        Remote s_Remotes[MaxRemotes];

        /*
         * "Weg" en "verslagen", tot de partner het weet : na een onderbreking of het laden gaan ze eruit zodra hij er weer
         * is. Daarna blijven ze staan : meldt hij een verslagen vijand toch nog, dan nog eens.
         */
        struct Farewell {
            std::uint32_t m_Number = 0;
            char          m_Name[48] = {};
            unsigned      m_State = 0;
            float         m_Pos[3] = {};
            int           m_Left = 0;       /* nog zo vaak sturen */
            std::uint64_t m_NextUs = 0, m_AtUs = 0;
        };
        constexpr int FarewellTimes = 3;
        Farewell s_Farewells[24];

        /* Kunstnummers van dit spel en de partner, ook afgelopen nummers (KnownWithoutActor). */
        std::uint32_t s_Known[128];
        int s_KnownNext = 0;

        std::uint64_t s_Frames = 0, s_NowUs = 0, s_ScopeOkUs = 0, s_StageRevision = 0, s_KnownTrack = 0;
        coop::session::SpatialScope s_Scope;
        std::uint32_t s_Serial = 0;
        float s_PlayerPos[3] = {};
        bool s_HavePlayer = false;
        int s_Logs = 0;
        constexpr int MaxLogs = 300;

        float Distance(const float a[3], const float b[3]) {
            const float dx = a[0] - b[0], dy = a[1] - b[1], dz = a[2] - b[2];
            return std::sqrt(dx * dx + dy * dy + dz * dz);
        }

        void LogMob(const char* name, std::uint32_t number, const char* what, const float pos[3]) {
            if (s_Logs++ < MaxLogs)
                Logging.Log("[botw-coop] nachtvijand : %s %08x %s op (%.1f, %.1f, %.1f)", name, number, what,
                    static_cast<double>(pos[0]), static_cast<double>(pos[1]), static_cast<double>(pos[2]));
        }

        Mob* MobByNumber(std::uint32_t number) {
            for (Mob& m : s_Mobs)
                if (number != 0 && m.m_Number == number)
                    return &m;
            return nullptr;
        }

        Mob* FreeMob() {
            for (Mob& m : s_Mobs)
                if (m.m_Role == Role::Free)
                    return &m;
            return nullptr;
        }

        Remote* FindRemote(std::uint32_t number) {
            for (Remote& r : s_Remotes)
                if (number != 0 && r.m_Number == number)
                    return &r;
            return nullptr;
        }

        bool HasActor(const Mob& m) { return m.m_Role == Role::Own || m.m_Role == Role::Paired || m.m_Role == Role::Copy; }

        /* Zelfde acteur als toen ? Alleen voor een adres dat nu in de lijst staat. De naam telt pas als er geen volgnummer
           is : een verse kopie heeft soms nog geen naam (zie leftovers.hpp). */
        bool SameActor(const Mob& m) {
            const std::uint32_t id = coop::game::GetActorId(m.m_Actor);
            return m.m_Id != 0 && id != 0 ? id == m.m_Id : std::strcmp(coop::game::GetActorName(m.m_Actor), m.m_Name) == 0;
        }

        bool Listed(const Mob& m) { return m.m_Actor != 0 && coop::game::IsActorListed(m.m_Actor) && SameActor(m); }

        void Note(std::uint32_t number) {
            for (const std::uint32_t n : s_Known)
                if (n == number)
                    return;
            s_Known[s_KnownNext++ % 128] = number;
            if (MobByNumber(number) == nullptr)
                coop::enemy_life::Forget(number); /* een bericht was ons voor */
        }

        Farewell* FindFarewell(std::uint32_t number) {
            for (Farewell& f : s_Farewells)
                if (number != 0 && f.m_Number == number)
                    return &f;
            return nullptr;
        }

        bool Send(std::uint32_t number, const char (&name)[48], unsigned state, int life, const float mtx[12]) {
            if (s_Scope.m_PeerTrack == 0)
                return false;
            Msg msg;
            msg.m_Number = number;
            msg.m_State = state;
            msg.m_Life = life;
            std::memcpy(msg.m_Name, name, sizeof(msg.m_Name));
            std::memcpy(msg.m_Mtx, mtx, sizeof(msg.m_Mtx));
            msg.m_Scope = s_Scope;
            msg.m_TimeMs = coop::clock::NowMs();
            return g_Outgoing.Push(msg);
        }

        void SayGoodbye(const Mob& m, std::uint32_t number, unsigned state) {
            Farewell* f = FindFarewell(number);
            if (f == nullptr) {
                f = &s_Farewells[0];
                for (Farewell& other : s_Farewells)
                    if (other.m_AtUs < f->m_AtUs)
                        f = &other; /* vrij, of de oudste */
            }
            *f = Farewell {};
            f->m_Number = number;
            std::memcpy(f->m_Name, m.m_Name, sizeof(f->m_Name));
            f->m_State = state;
            std::memcpy(f->m_Pos, m.m_Pos, sizeof(f->m_Pos));
            f->m_Left = FarewellTimes;
            f->m_AtUs = s_NowUs;
        }

        void SendFarewells() {
            for (Farewell& f : s_Farewells) {
                if (f.m_Left == 0 || s_NowUs < f.m_NextUs)
                    continue;
                if (f.m_State == rules::Gone && rules::OwnerOf(f.m_Number) != coop::session::g_LocalId) {
                    f.m_Left = 0; /* ander spelernummer gekregen : de partner heeft ons oude al opgeruimd */
                    continue;
                }
                const float mtx[12] = { 1, 0, 0, f.m_Pos[0], 0, 1, 0, f.m_Pos[1], 0, 0, 1, f.m_Pos[2] };
                if (Send(f.m_Number, f.m_Name, f.m_State, 0, mtx)) {
                    f.m_Left--;
                    f.m_NextUs = s_NowUs + rules::AnnounceUs;
                }
            }
        }

        /* Het nummer hoort niet meer bij deze acteur : ook enemy_life laat hem los, anders blijven zijn animaties
           geblokkeerd (gevolgde kopie). */
        void DropNumber(Mob& m) {
            if (m.m_Number != 0)
                coop::enemy_life::Forget(m.m_Number);
            m.m_Number = 0;
        }

        /* Acteur (of aanvraag) weghalen. De plek komt pas vrij als hij echt uit de lijst is : anders zou de scan hem als
           een nieuwe eigen vijand zien. */
        void Remove(Mob& m, const char* why) {
            LogMob(m.m_Name, m.m_Number, why, m.m_Pos);
            if (m.m_Role == Role::Creating) {
                coop::game::CancelActorRequest(m.m_Handle);
                DropNumber(m);
                m = Mob {};
                return;
            }
            DropNumber(m);
            m.m_Was = 0;
            /* De laatste scan kan te oud zijn : het adres van een vrijgegeven acteur nooit gebruiken. */
            if (!Listed(m)) {
                m = Mob {};
                return;
            }
            m.m_Role = Role::Leaving;
            if (m.m_LastLife == 0) {
                m.m_RetryUs = s_NowUs + DyingUs; /* sterft hier al : laten uitsterven, daarna pas weghalen */
                return;
            }
            m.m_RetryUs = s_NowUs + RetryUs;
            if (coop::game::GetActorState(m.m_Actor) != 3)
                coop::game::DeleteActor(m.m_Actor);
        }

        /* Gekoppelde vijand weer gewoon van ons. */
        void Release(Mob& m, const char* why) {
            LogMob(m.m_Name, m.m_Number, why, m.m_Pos);
            m.m_Was = m.m_Number;
            DropNumber(m);
            m.m_Role = Role::Own;
            m.m_SinceUs = s_NowUs;
        }

        /* ---- Lijst van het spel ---- */

        void ReadLife(Mob& m) {
            int life = 0, maxLife = 0;
            std::uintptr_t lifePtr = 0;
            if (!coop::game::GetEnemyLife(m.m_Actor, life, maxLife, lifePtr))
                return;
            if (!m.m_LifeSet && (m.m_Role == Role::Copy || m.m_Role == Role::Paired)) {
                const Remote* r = FindRemote(m.m_Number);
                if (r != nullptr && r->m_Life > 0 && r->m_Life < life && coop::game::SetActorLifeValue(m.m_Actor, r->m_Life))
                    life = r->m_Life;
                m.m_LifeSet = true;
            }
            m.m_LastLife = life < 0 ? 0 : life;
        }

        bool OnActor(const coop::game::ActorInfo& info, void*) {
            const int state = coop::game::GetActorState(info.m_Actor);
            if (state == 3)
                return false; /* wordt al verwijderd */
            for (Mob& m : s_Mobs) {
                if (m.m_Role == Role::Free || m.m_Actor != info.m_Actor)
                    continue;
                if (m.m_Id == 0 && m.m_Role == Role::Copy)
                    m.m_Id = coop::game::GetActorId(m.m_Actor); /* nu pas leesbaar */
                if (!SameActor(m))
                    continue;
                m.m_SeenUs = s_NowUs;
                std::memcpy(m.m_Pos, info.m_Pos, sizeof(m.m_Pos));
                if (HasActor(m)) {
                    ReadLife(m);
                } else if (m.m_Role == Role::Leaving) {
                    const int before = m.m_LastLife;
                    ReadLife(m);
                    if (s_NowUs >= m.m_RetryUs || (before == 0 && m.m_LastLife > 0)) { /* stierf toch niet (skelet bouwt zich op) */
                        m.m_RetryUs = s_NowUs + RetryUs;
                        coop::game::DeleteActor(m.m_Actor);
                    }
                }
                return false;
            }
            if (state != 1 || info.m_HashId != 0 || !rules::Allowed(info.m_Name))
                return false; /* ook een kopie in aanmaak : die slaapt tot ReleaseAndWakeActor */
            if (Mob* m = FreeMob()) {
                m->m_Role = Role::Own;
                m->m_Actor = info.m_Actor;
                m->m_Id = coop::game::GetActorId(info.m_Actor);
                std::strncpy(m->m_Name, info.m_Name, sizeof(m->m_Name) - 1);
                std::memcpy(m->m_Pos, info.m_Pos, sizeof(m->m_Pos));
                m->m_SinceUs = m->m_SeenUs = s_NowUs;
                ReadLife(*m);
                LogMob(m->m_Name, 0, "hier opgedoken", m->m_Pos);
            }
            return false;
        }

        void Scan() {
            coop::game::ForEachListedActor(OnActor, nullptr);
            for (Mob& m : s_Mobs) {
                if ((!HasActor(m) && m.m_Role != Role::Leaving) || s_NowUs - m.m_SeenUs < (m.m_Role == Role::Copy && m.m_LastLife < 0 ? FreshUs : VanishUs))
                    continue;
                const std::uint32_t number = m.m_Number != 0 ? m.m_Number : m.m_Was;
                if (HasActor(m) && number != 0) {
                    /* Ver weg verdwenen met leven 0 : kan ook een uiteengevallen skelet zijn dat het spel uitlaadt. */
                    const bool killed = m.m_LastLife == 0
                        && (!rules::IsBone(m.m_Name) || Distance(m.m_Pos, s_PlayerPos) < rules::CreateRadius);
                    LogMob(m.m_Name, number, killed ? "hier verslagen" : "hier verdwenen (niet verslagen)", m.m_Pos);
                    if (killed || (m.m_Role == Role::Own && m.m_Number != 0))
                        SayGoodbye(m, number, killed ? rules::Killed : rules::Gone);
                    if (Remote* r = FindRemote(number)) {
                        if (m.m_Created && Distance(m.m_Pos, s_PlayerPos) < rules::CreateRadius)
                            r->m_Vanished++;
                        r->m_Done = killed || r->m_Vanished >= MaxVanished;
                        r->m_NotBeforeUs = s_NowUs + AgainUs;
                    }
                    DropNumber(m);
                }
                m = Mob {};
            }
        }

        /* ---- Berichten ---- */

        void Finish(std::uint32_t number, const char* why, bool killed, bool gone = false) {
            if (Mob* m = MobByNumber(number)) {
                if (m->m_Role == Role::Paired && !killed)
                    Release(*m, why); /* door ons eigen spel gemaakt : dat ruimt hem zelf op */
                else
                    Remove(*m, why);
            }
            for (Mob& m : s_Mobs) {
                if (number == 0 || m.m_Was != number)
                    continue;
                if (killed)
                    Remove(m, why);
                else if (gone)
                    m.m_Was = 0;
            }
            if (Remote* r = FindRemote(number))
                *r = Remote {};
        }

        void Handle(const Msg& msg) {
            constexpr const char* KilledText = "door de partner verslagen, hier weggehaald";
            if (rules::OwnerOf(msg.m_Number) == coop::session::g_LocalId) {
                /* Onze vijand : de partner kan alleen melden dat hij hem versloeg. */
                if (msg.m_State == rules::Killed)
                    Finish(msg.m_Number, KilledText, true);
                return;
            }
            if (msg.m_State != rules::Alive) {
                const bool killed = msg.m_State == rules::Killed;
                Finish(msg.m_Number, killed ? KilledText : "weg bij de partner", killed, !killed);
                return;
            }
            if (Farewell* f = FindFarewell(msg.m_Number); f != nullptr && f->m_State == rules::Killed) {
                if (f->m_Left == 0 && s_NowUs >= f->m_NextUs + RetryUs)
                    f->m_Left = 1; /* de partner heeft onze melding niet gekregen */
                return;
            }
            Remote* r = FindRemote(msg.m_Number);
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
                const float pos[3] = { msg.m_Mtx[3], msg.m_Mtx[7], msg.m_Mtx[11] };
                LogMob(r->m_Name, r->m_Number, "gemeld door de partner", pos);
            } else if (std::strcmp(r->m_Name, msg.m_Name) != 0) {
                return;
            }
            r->m_Life = msg.m_Life;
            std::memcpy(r->m_Mtx, msg.m_Mtx, sizeof(r->m_Mtx));
            r->m_LastUs = s_NowUs;
        }

        /* ---- Koppelen, kopieren, melden ---- */

        /* Alleen een eigen vijand zonder nummer : die is nog niet gemeld, dus kruiselings koppelen kan niet.
           copy : onze kopie van dezelfde vijand, die dan plaatsmaakt. */
        bool TryPair(const Remote& r, const float pos[3], Mob* copy = nullptr) {
            Mob* best = nullptr;
            float bestDist = rules::PairRadius;
            for (Mob& m : s_Mobs) {
                if (m.m_Role != Role::Own || m.m_Number != 0 || m.m_LastLife == 0 || m.m_SeenUs != s_NowUs
                    || std::strcmp(m.m_Name, r.m_Name) != 0)
                    continue;
                const float d = m.m_Was == r.m_Number ? 0.0f : Distance(m.m_Pos, pos); /* na een onderbreking : dezelfde weer */
                if (d <= bestDist) {
                    best = &m;
                    bestDist = d;
                }
            }
            if (best == nullptr)
                return false;
            if (copy != nullptr)
                Remove(*copy, "eigen vijand gevonden, kopie weg");
            best->m_Role = Role::Paired;
            best->m_Number = r.m_Number;
            best->m_Was = 0;
            best->m_LifeSet = false;
            ReadLife(*best); /* meteen het leven van de partner : anders ziet enemy_life straks een klap van ons */
            LogMob(r.m_Name, r.m_Number, "gekoppeld aan onze eigen vijand", best->m_Pos);
            return true;
        }

        void Create(Remote& r, const float pos[3]) {
            int copies = 0;
            for (const Mob& m : s_Mobs)
                copies += m.m_Created && m.m_Role != Role::Dead; /* een mislukte kopie houdt zijn plek, maar telt niet mee */
            Mob* m = copies < rules::MaxCopies ? FreeMob() : nullptr;
            if (m == nullptr)
                return; /* later opnieuw */
            if (!coop::game::RequestCreateActor(r.m_Name, pos, m->m_Handle)) {
                /* Heeft het spel de aanvraag toch al aan de plek gehangen, dan die plek niet hergebruiken. */
                if (m->m_Handle.m_Unit != 0) {
                    m->m_Role = Role::Dead;
                    m->m_Created = true;
                } else {
                    *m = Mob {};
                }
                r.m_Done = true;
                LogMob(r.m_Name, r.m_Number, "kopie GEWEIGERD door het spel", pos);
                return;
            }
            m->m_Role = Role::Creating;
            m->m_Created = true;
            m->m_Number = r.m_Number;
            m->m_SinceUs = s_NowUs;
            std::memcpy(m->m_Name, r.m_Name, sizeof(m->m_Name));
            std::memcpy(m->m_Pos, pos, sizeof(m->m_Pos));
            LogMob(r.m_Name, r.m_Number, "kopie aangevraagd", pos);
        }

        void PollCreating() {
            for (Mob& m : s_Mobs) {
                if (m.m_Role != Role::Creating)
                    continue;
                const int status = coop::game::GetHandleStatus(m.m_Handle);
                if (status == 2) {
                    const std::uintptr_t actor = coop::game::ReleaseAndWakeActor(m.m_Handle);
                    if (actor != 0) {
                        m.m_Role = Role::Copy;
                        m.m_Actor = actor;
                        m.m_Id = coop::game::GetActorId(actor);
                        m.m_SeenUs = s_NowUs;
                        LogMob(m.m_Name, m.m_Number, "kopie staat er", m.m_Pos);
                        continue;
                    }
                }
                if (status == 2 || m.m_Handle.m_Failed || status == 3 || status == 5) {
                    LogMob(m.m_Name, m.m_Number, "kopie MISLUKT", m.m_Pos);
                    if (Remote* r = FindRemote(m.m_Number))
                        r->m_Done = true;
                    DropNumber(m);
                    m.m_Role = Role::Dead;
                } else if (!m.m_SlowLogged && s_NowUs - m.m_SinceUs > SlowCreateUs) {
                    m.m_SlowLogged = true;
                    LogMob(m.m_Name, m.m_Number, "kopie na 10 s nog niet klaar", m.m_Pos);
                }
            }
        }

        void UpdateRemotes(bool bonesGone, bool wait) {
            for (Remote& r : s_Remotes) {
                if (r.m_Number == 0)
                    continue;
                if (s_NowUs - r.m_LastUs > rules::SilenceUs) {
                    Finish(r.m_Number, "partner meldt hem niet meer", false);
                    continue;
                }
                const float pos[3] = { r.m_Mtx[3], r.m_Mtx[7], r.m_Mtx[11] };
                if (Mob* m = MobByNumber(r.m_Number)) {
                    if (!m->m_Created)
                        continue;
                    if (bonesGone && rules::IsBone(m->m_Name)) {
                        Remove(*m, "dag, kopie weg");
                        r.m_Done = true;
                    } else if (m->m_LastLife == 0) {
                        continue; /* sterft hier : Scan meldt hem zo als verslagen */
                    } else if (Distance(m->m_Pos, s_PlayerPos) > rules::KeepRadius) {
                        Remove(*m, "te ver weg, kopie weg");
                    } else if (s_NowUs - m->m_SinceUs < rules::PairWindowUs) {
                        TryPair(r, pos, m); /* ons spel liet hem net iets later zelf opduiken */
                    }
                    continue;
                }
                if (r.m_Done || r.m_Life <= 0)
                    continue;
                if (TryPair(r, pos))
                    continue;
                if (Distance(pos, s_PlayerPos) >= rules::CreateRadius) {
                    r.m_FirstUs = s_NowUs; /* het zoeken begint pas als wij in de buurt zijn */
                    continue;
                }
                if ((wait && s_NowUs - r.m_FirstUs < rules::PairWindowUs) || s_NowUs < r.m_NotBeforeUs)
                    continue;
                if (!(bonesGone && rules::IsBone(r.m_Name)))
                    Create(r, pos);
            }
        }

        std::uint32_t NewNumber() {
            if (s_Serial == 0) /* na een herstart van het spel niet dezelfde nummers : de server bewaart levens per nummer */
                s_Serial = static_cast<std::uint32_t>((s_NowUs * 2654435761u) >> 8);
            do
                s_Serial = (s_Serial + 1) & 0xffffffu;
            while (s_Serial == 0);
            return rules::MakeNumber(coop::session::g_LocalId, s_Serial);
        }

        void AnnounceOwn(std::uint64_t waitUs) {
            for (Mob& m : s_Mobs) {
                if (m.m_Role != Role::Own)
                    continue;
                if (m.m_Number != 0 && rules::OwnerOf(m.m_Number) != coop::session::g_LocalId) {
                    m.m_Was = m.m_Number; /* opnieuw verbonden met een ander spelernummer */
                    DropNumber(m);
                    m.m_SinceUs = s_NowUs;
                }
                if (m.m_Number == 0) {
                    /* Leven nog niet leesbaar (-1) of al op : niet melden. */
                    if (m.m_LastLife <= 0 || s_NowUs - m.m_SinceUs < waitUs)
                        continue;
                    m.m_Number = NewNumber();
                    m.m_Was = 0;
                    Note(m.m_Number);
                    m.m_SentUs = 0;
                    LogMob(m.m_Name, m.m_Number, "gemeld aan de partner", m.m_Pos);
                }
                /* Net uit de lijst : adres niet meer lezen, Scan beslist zo of hij weg is. */
                if (m.m_SeenUs != s_NowUs || (m.m_SentUs != 0 && s_NowUs - m.m_SentUs < rules::AnnounceUs))
                    continue;
                float mtx[12];
                coop::game::GetActorMtx(m.m_Actor, mtx);
                if (Send(m.m_Number, m.m_Name, rules::Alive, m.m_LastLife < 0 ? 0 : m.m_LastLife, mtx))
                    m.m_SentUs = s_NowUs;
            }
        }

        /* Begin (ready onwaar) en einde van het laden. Acteurs die er daarna nog staan (de wereld was maar even niet klaar)
           houden hun rol en nummer ; van de rest hoort de partner meteen dat hij weg is, zodat zijn kopie niet naast de
           nieuwe vijand van ons spel blijft staan. */
        void OnWorldChange(bool ready) {
            for (Mob& m : s_Mobs) {
                if (m.m_Role == Role::Creating) {
                    coop::game::CancelActorRequest(m.m_Handle);
                    DropNumber(m);
                    m = Mob {};
                } else if (ready && (HasActor(m) || m.m_Role == Role::Leaving) && !Listed(m)) {
                    const std::uint32_t number = m.m_Number != 0 ? m.m_Number : m.m_Was;
                    const bool killed = HasActor(m) && m.m_LastLife == 0 && !rules::IsBone(m.m_Name);
                    if (number != 0 && (killed || (m.m_Role == Role::Own && m.m_Number != 0)))
                        SayGoodbye(m, number, killed ? rules::Killed : rules::Gone);
                    DropNumber(m);
                    m = Mob {};
                } else if (m.m_Role == Role::Own && m.m_Number == 0) {
                    m.m_SinceUs = s_NowUs;
                }
            }
            if (!ready)
                return;
            for (Remote& r : s_Remotes) {
                if (MobByNumber(r.m_Number) != nullptr)
                    r.m_LastUs = s_NowUs;
                else
                    r = Remote {};
            }
        }

        /* Partner weg (BYE, stilte, andere scene) of net terug : alles van hem opruimen en opnieuw zoeken. */
        void OnPartnerChange() {
            for (Mob& m : s_Mobs) {
                /* Sterft hier nog : nu al als verslagen onthouden, zijn nummer gaat zo weg. Een skelet niet : dat kan zich
                   misschien weer opbouwen. */
                if ((m.m_Role == Role::Copy || m.m_Role == Role::Paired) && m.m_LastLife == 0 && !rules::IsBone(m.m_Name))
                    SayGoodbye(m, m.m_Number, rules::Killed);
                if (m.m_Role == Role::Creating || m.m_Role == Role::Copy)
                    Remove(m, "partner weg, kopie weg");
                else if (m.m_Role == Role::Paired)
                    Release(m, "partner weg, weer van ons");
                else if (m.m_Role == Role::Own && m.m_Number == 0)
                    m.m_SinceUs = s_NowUs;
            }
            for (Remote& r : s_Remotes)
                r = Remote {};
            /* "Verslagen" van net voor de onderbreking kan verloren zijn. */
            for (Farewell& f : s_Farewells)
                if (f.m_State == rules::Killed) {
                    f.m_Left = FarewellTimes;
                    f.m_NextUs = 0;
                }
        }

        void UpdateScope(const coop::game::LoadedStage& stage) {
            auto peer = coop::session::g_Remote.ScopeInStage(stage);
            if (peer.m_PeerTrack != 0)
                s_ScopeOkUs = s_NowUs;
            else if (s_Scope.m_PeerTrack != 0 && stage.m_Revision == s_StageRevision && coop::session::g_Remote.IsActive()
                     && s_NowUs - s_ScopeOkUs < ScopeGraceUs)
                peer = s_Scope;
            if (stage.m_Revision != s_StageRevision) {
                s_StageRevision = stage.m_Revision;
                OnWorldChange(stage.m_Revision != 0);
            }
            /* Tijdens het laden is er geen stand van de partner : pas daarna vergelijken. */
            if (stage.m_Revision != 0 && peer.m_PeerTrack != s_KnownTrack) {
                s_KnownTrack = peer.m_PeerTrack;
                OnPartnerChange();
            }
            s_Scope = peer;
        }

        /* ---- Meting voor de testbouw ---- */

#ifdef COOP_TEST_KIT
        /* Welke Enemy_* hebben HashId 0, hoe lang leven ze, en wat gebeurt er bij dageraad ? Werkt ook met
           night_enemies=0 en zonder partner. Namen uit night_rules met een kaartnummer staan er ook bij : dan klopt onze
           aanname niet. */
        struct Seen {
            std::uintptr_t m_Actor = 0;
            std::uint32_t  m_Hash = 0;
            char           m_Name[48] = {};
            int            m_State = -1;
            int            m_Life = -1, m_MaxLife = -1;
            float          m_Pos[3] = {};
            float          m_Hour = 0;
            std::uint64_t  m_SinceUs = 0, m_SeenUs = 0;
        };
        Seen s_SeenActors[96];
        int s_DiagLogs = 0, s_WithNumber = 0, s_LastHour = -1;
        float s_Hour = -1.0f;
        std::uint64_t s_OverviewUs = 0;
        constexpr int MaxDiagLogs = 1500;

        void LogSeen(const Seen& s, const char* what) {
            if (s_DiagLogs++ < MaxDiagLogs)
                Logging.Log("[botw-coop] nachtmeting : %s %08x %s, %.2f uur, leeft %.1f s (sinds %.2f uur), leven %d/%d, status %d, op (%.1f, %.1f, %.1f), %.0f m",
                    s.m_Name, s.m_Hash, what, static_cast<double>(s_Hour), static_cast<double>(s_NowUs - s.m_SinceUs) / 1e6,
                    static_cast<double>(s.m_Hour), s.m_Life, s.m_MaxLife, s.m_State, static_cast<double>(s.m_Pos[0]),
                    static_cast<double>(s.m_Pos[1]), static_cast<double>(s.m_Pos[2]), static_cast<double>(Distance(s.m_Pos, s_PlayerPos)));
        }

        bool OnActorDiag(const coop::game::ActorInfo& info, void*) {
            if (info.m_Name == nullptr || std::strncmp(info.m_Name, "Enemy_", 6) != 0)
                return false;
            if (info.m_HashId != 0 && !rules::Allowed(info.m_Name)) {
                s_WithNumber++;
                return false;
            }
            Seen* slot = nullptr;
            for (Seen& s : s_SeenActors) {
                if (s.m_Actor == info.m_Actor && s.m_Hash == info.m_HashId
                    && std::strncmp(s.m_Name, info.m_Name, sizeof(s.m_Name) - 1) == 0) {
                    slot = &s;
                    break;
                }
                if (slot == nullptr && s.m_Actor == 0)
                    slot = &s;
            }
            if (slot == nullptr)
                return false;
            const bool fresh = slot->m_Actor == 0;
            if (fresh) {
                *slot = Seen {};
                slot->m_Actor = info.m_Actor;
                slot->m_Hash = info.m_HashId;
                std::strncpy(slot->m_Name, info.m_Name, sizeof(slot->m_Name) - 1);
                slot->m_SinceUs = s_NowUs;
                slot->m_Hour = s_Hour;
            }
            slot->m_SeenUs = s_NowUs;
            std::memcpy(slot->m_Pos, info.m_Pos, sizeof(slot->m_Pos));
            const int stateBefore = slot->m_State, lifeBefore = slot->m_Life;
            slot->m_State = coop::game::GetActorState(info.m_Actor);
            int life = 0, maxLife = 0;
            std::uintptr_t lifePtr = 0;
            if (coop::game::GetEnemyLife(info.m_Actor, life, maxLife, lifePtr)) {
                slot->m_Life = life;
                slot->m_MaxLife = maxLife;
            }
            if (fresh)
                LogSeen(*slot, "verschijnt");
            else if (slot->m_State != stateBefore)
                LogSeen(*slot, "andere status");
            else if (slot->m_Life == 0 && lifeBefore != 0)
                LogSeen(*slot, "leven op");
            else if (slot->m_Life > 0 && lifeBefore == 0)
                LogSeen(*slot, "leeft WEER");
            return false;
        }

        void DiagFrame() {
            coop::game::WorldState world;
            s_Hour = coop::game::ReadWorld(world) ? world.m_Time / 15.0f : -1.0f;
            s_WithNumber = 0;
            coop::game::ForEachListedActor(OnActorDiag, nullptr);
            int left = 0;
            for (Seen& s : s_SeenActors) {
                if (s.m_Actor == 0)
                    continue;
                if (s.m_SeenUs != s_NowUs) {
                    LogSeen(s, "VERDWENEN");
                    s = Seen {};
                    continue;
                }
                left++;
            }
            /* Elk uur van het spel (~1 minuut) : wat staat er nog ? Rond 5 uur is dat het antwoord op "dageraad". */
            const int hour = static_cast<int>(s_Hour);
            if (hour == s_LastHour && s_NowUs - s_OverviewUs < 120000000)
                return;
            s_LastHour = hour;
            s_OverviewUs = s_NowUs;
            if (s_DiagLogs++ < MaxDiagLogs)
                Logging.Log("[botw-coop] nachtmeting : overzicht %.2f uur, %d zonder kaartnummer (of nachtsoort), %d gewone kaartvijand(en)",
                    static_cast<double>(s_Hour), left, s_WithNumber);
            for (const Seen& s : s_SeenActors)
                if (s.m_Actor != 0)
                    LogSeen(s, "staat er nog");
        }
#endif
    }

    void OnFrame() {
        s_Frames++;
        s_NowUs = coop::clock::NowUs();
        const auto stage = coop::game::ReadLoadedStage();
        coop::game::PlayerState player;
        s_HavePlayer = stage.m_Revision != 0 && coop::game::ReadPlayer(player) && player.m_PlayerActor != 0;
        if (s_HavePlayer)
            std::memcpy(s_PlayerPos, player.m_Pos, sizeof(s_PlayerPos));
#ifdef COOP_TEST_KIT
        if (s_HavePlayer && s_Frames % ScanEvery == 1)
            DiagFrame();
#endif
        Msg msg;
        if (!coop::config::g_NightEnemies) {
            while (g_Incoming.Pop(msg))
                Note(msg.m_Number);
            return;
        }
        UpdateScope(stage);
        while (g_Incoming.Pop(msg)) {
            Note(msg.m_Number);
            if (s_HavePlayer && msg.m_Scope.Matches(s_Scope))
                Handle(msg);
        }
        if (!s_HavePlayer)
            return;
        PollCreating();
        if (s_Frames % ScanEvery != 0)
            return;
        Scan();
        const int localId = coop::session::g_LocalId;
        if (s_Scope.m_PeerTrack == 0 || localId <= 0 || localId > 255)
            return;
        coop::game::WorldState world;
        const bool bonesGone = coop::game::ReadWorld(world) && rules::BonesGone(world.m_Time);
        const int partnerId = coop::session::g_Remote.Id();
        UpdateRemotes(bonesGone, rules::WeWaitAndPair(localId, partnerId)); /* eerst koppelen, dan pas de rest zelf melden */
        SendFarewells();
        AnnounceOwn(rules::AnnounceWaitUs(localId, partnerId));
    }

    bool Number(coop::game::ActorInfo& info) {
        if (!coop::config::g_NightEnemies || info.m_HashId != 0 || info.m_Name == nullptr
            || std::strncmp(info.m_Name, "Enemy_", 6) != 0)
            return false;
        for (const Mob& m : s_Mobs)
            if (HasActor(m) && m.m_Number != 0 && m.m_Actor == info.m_Actor && SameActor(m)) {
                info.m_HashId = m.m_Number;
                return true;
            }
        return false;
    }

    bool KnownWithoutActor(std::uint32_t number) {
        if (number == 0 || MobByNumber(number) != nullptr)
            return false;
        for (const std::uint32_t n : s_Known)
            if (n == number)
                return true;
        return false;
    }

}
