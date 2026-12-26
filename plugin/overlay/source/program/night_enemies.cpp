#include "night_enemies.hpp"

#include "aggro_rules.hpp"
#include "clock.hpp"
#include "config.hpp"
#include "enemy_life.hpp"
#include "enemy_presence.hpp"
#include "log_budget.hpp"
#include "night_rules.hpp"
#include "players.hpp"
#include "player_rows.hpp"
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
        constexpr std::uint64_t YieldUs = 3000000;      /* moest plaatsmaken : zo lang wachten met een nieuwe */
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
            bool           m_GearRead = false;
            std::uintptr_t m_Actor = 0;
            std::uint32_t  m_Id = 0;           /* volgnummer van de acteur : zo valt een hergebruikt adres op */
            coop::game::ActorHandle m_Handle;  /* de tabel is statisch : het spel onthoudt dit adres */
            char           m_Name[48] = {};
            std::uint32_t  m_Number = 0;
            std::uint32_t  m_Was = 0;          /* losgelaten bij een onderbreking : was gekoppeld aan dit nummer. Blijft staan als
                                                  hij intussen een eigen nummer kreeg : meldt de partner de zijne weer, dan zijn
                                                  het niet ineens twee vijanden */
            coop::game::EnemyGear m_Gear;
            int            m_LastLife = -1;    /* -1 = nog niet gelezen */
            float          m_Pos[3] = {};
            std::uint64_t  m_FightUs = 0;      /* laatst gezien dat hij vocht of geraakt werd */
            std::uint64_t  m_SinceUs = 0;
            std::uint64_t  m_SeenUs = 0;
            std::uint64_t  m_SentUs = 0;
            std::uint64_t  m_RetryUs = 0;
        };
        constexpr int MaxMobs = 48;
        Mob s_Mobs[MaxMobs];

        /* Vijand die de partner meldt. */
        struct Remote {
            std::uint32_t m_Number = 0;
            char          m_Name[48] = {};
            int           m_Life = 0;
            float         m_Mtx[12] = {};
            coop::game::EnemyGear m_Gear;
            std::uint64_t m_FirstUs = 0, m_LastUs = 0;
            bool          m_Fighting = false; /* laatste reeks van de partner hoort bij een gevecht */
            std::uint64_t m_FightUs = 0;      /* laatst gehoord dat hij vocht of geraakt werd */
            bool          m_Done = false;     /* hier klaar : niet nog eens maken */
            std::uint64_t m_NotBeforeUs = 0;  /* eerder geen nieuwe kopie */
            int           m_Vanished = 0;     /* zo vaak verdween onze kopie vanzelf */
            bool          m_Swapped = false;  /* onze eigen vijand maakte al eens plaats om zijn wapens */
            const char*   m_WhyNot = nullptr; /* waarom er nog geen kopie is, al in het log gezet */
        };
        constexpr int MaxRemotes = 48; /* evenveel : zoveel kan de partner er melden */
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
        float s_Time = 12.0f * 15.0f; /* TimeMgr::mTime ; onbekend telt als dag */
        coop::log_budget::Budget s_Logs { 300 };

        float Distance(const float a[3], const float b[3]) {
            const float dx = a[0] - b[0], dy = a[1] - b[1], dz = a[2] - b[2];
            return std::sqrt(dx * dx + dy * dy + dz * dz);
        }

        void LogMob(const char* name, std::uint32_t number, const char* what, const float pos[3]) {
            if (s_Logs.Allow())
                Logging.Log("[botw-coop] nachtvijand : %s %08x %s op (%.1f, %.1f, %.1f)", name, number, what,
                    static_cast<double>(pos[0]), static_cast<double>(pos[1]), static_cast<double>(pos[2]));
        }

        void LogGear(std::uint32_t number, const char* name, const coop::game::EnemyGear& gear) {
            const auto& g = gear.m_Items;
            if (s_Logs.Allow())
                Logging.Log("[botw-coop] nachtvijand : %s %08x wapens %s %s %s %s, pijl %s", name, number, g[0], g[1], g[2], g[3], g[4]);
        }

        bool SameWeapons(const coop::game::EnemyGear& a, const coop::game::EnemyGear& b) {
            return !a.m_Known || !b.m_Known || rules::SameWeapons(a.m_Items, b.m_Items, coop::game::EnemyGear::Arrow);
        }

        /* Een keer per reden : zo staat in het log waarom een gemelde vijand hier niet te zien is. */
        void WhyNot(Remote& r, const char* why, const float pos[3]) {
            if (r.m_WhyNot == why)
                return;
            r.m_WhyNot = why;
            LogMob(r.m_Name, r.m_Number, why, pos);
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

        bool Send(std::uint32_t number, const char (&name)[48], unsigned state, int life, const float mtx[12],
            const coop::game::EnemyGear& gear = {}) {
            if (s_Scope.m_PeerTrack == 0)
                return false;
            Msg msg;
            msg.m_Number = number;
            msg.m_State = state;
            msg.m_Life = life;
            std::memcpy(msg.m_Name, name, sizeof(msg.m_Name));
            std::memcpy(msg.m_Mtx, mtx, sizeof(msg.m_Mtx));
            msg.m_Gear = gear;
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

        /* Gekoppelde vijand (of overgenomen kopie) gewoon van ons. */
        void Release(Mob& m, const char* why) {
            LogMob(m.m_Name, m.m_Number, why, m.m_Pos);
            m.m_Was = m.m_Number;
            DropNumber(m);
            m.m_Role = Role::Own;
            m.m_SinceUs = s_NowUs;
        }

        bool Adoptable(const Mob& m) {
            return m.m_Role == Role::Copy && s_HavePlayer && Listed(m)
                && rules::MayAdopt(m.m_Name, m.m_LastLife, Distance(m.m_Pos, s_PlayerPos), s_Time);
        }

        /* Staat de eigenaar zelf ver van deze vijand ? Plek onbekend : nee, dan gaat de kopie weg zoals altijd. */
        bool OwnerLeftIt(const Mob& m) {
            if (coop::players::Many()) {
                float at[3];
                return coop::players::PosIn(rules::OwnerOf(m.m_Number), coop::game::ReadLoadedStage().m_Key, coop::clock::NowMs(), at)
                    && rules::OwnerLeftIt(Distance(m.m_Pos, at));
            }
            coop::session::Sample prev, last;
            std::uint64_t updates = 0;
            if (!coop::session::g_Remote.Snapshot(prev, last, updates))
                return false;
            const float pos[3] = { last.m_Mtx[3], last.m_Mtx[7], last.m_Mtx[11] };
            return rules::OwnerLeftIt(Distance(m.m_Pos, pos));
        }

        /* Overgenomen kopieen ruimt ons spel misschien niet zelf op : zelfde grenzen als een gewone kopie. */
        void CleanAdopted(bool bonesGone) {
            for (Mob& m : s_Mobs) {
                if (m.m_Role != Role::Own || !m.m_Created || m.m_LastLife == 0)
                    continue;
                const bool day = bonesGone && rules::IsBone(m.m_Name);
                if (!day && Distance(m.m_Pos, s_PlayerPos) <= rules::KeepRadius)
                    continue;
                if (m.m_Number != 0)
                    SayGoodbye(m, m.m_Number, rules::Gone);
                Remove(m, day ? "dag, overgenomen kopie weg" : "te ver weg, overgenomen kopie weg");
            }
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
            if (life < m.m_LastLife || coop::enemy_life::IsFighting(m.m_Number))
                m.m_FightUs = s_NowUs;
            m.m_LastLife = life < 0 ? 0 : life;
        }

        void ReadGear(Mob& m) {
            if (m.m_GearRead || coop::game::GetActorState(m.m_Actor) != 1 || !coop::game::ReadEnemyGear(m.m_Actor, m.m_Gear))
                return;
            m.m_GearRead = true;
            LogGear(m.m_Number, m.m_Name, m.m_Gear);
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
                    ReadGear(m);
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
            if (coop::enemy_presence::IsCopy(info.m_Actor))
                return false; /* kopie van een kaartvijand van de partner : die heeft al een nummer */
            int life = 0, maxLife = 0;
            std::uintptr_t lifePtr = 0;
            if (!rules::IsBone(info.m_Name) && coop::game::GetEnemyLife(info.m_Actor, life, maxLife, lifePtr) && life <= 0)
                return false; /* resten van een uiteengevallen vleermuiszwerm */
            if (Mob* m = FreeMob()) {
                m->m_Role = Role::Own;
                m->m_Actor = info.m_Actor;
                m->m_Id = coop::game::GetActorId(info.m_Actor);
                std::strncpy(m->m_Name, info.m_Name, sizeof(m->m_Name) - 1);
                std::memcpy(m->m_Pos, info.m_Pos, sizeof(m->m_Pos));
                m->m_SinceUs = m->m_SeenUs = s_NowUs;
                ReadLife(*m);
                LogMob(m->m_Name, 0, "hier opgedoken", m->m_Pos);
                ReadGear(*m);
            }
            return false;
        }

        void Scan() {
            coop::game::ForEachNamedActor(coop::game::IsEnemyName, OnActor, nullptr);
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
                    if (killed && m.m_Was != 0 && m.m_Was != number)
                        SayGoodbye(m, m.m_Was, rules::Killed);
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
                else if (!killed && Adoptable(*m) && (!gone || OwnerLeftIt(*m)))
                    Release(*m, "eigenaar weg, kopie blijft en is nu van ons");
                else
                    Remove(*m, why);
            }
            for (Mob& m : s_Mobs) {
                if (number == 0 || m.m_Was != number)
                    continue;
                if (killed) {
                    if (m.m_Number != 0)
                        SayGoodbye(m, m.m_Number, rules::Killed); /* had intussen een eigen nummer */
                    Remove(m, why);
                } else if (gone) {
                    m.m_Was = 0;
                }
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
            if (msg.m_Life < r->m_Life)
                r->m_FightUs = s_NowUs;
            r->m_Life = msg.m_Life;
            std::memcpy(r->m_Mtx, msg.m_Mtx, sizeof(r->m_Mtx));
            if (msg.m_Gear.m_Known)
                r->m_Gear = msg.m_Gear;
            r->m_LastUs = s_NowUs;
        }

        /* ---- Koppelen, kopieren, melden ---- */

        bool Create(Remote& r, const float pos[3], bool mayMakeRoom);

        bool CopyFits(const Remote& r, const float pos[3]) {
            return Distance(pos, s_PlayerPos) < rules::CreateRadius && s_NowUs >= r.m_NotBeforeUs
                && !(rules::BonesGone(s_Time) && rules::IsBone(r.m_Name));
        }

        /* Alleen een eigen vijand zonder nummer : die is nog niet gemeld, dus kruiselings koppelen kan niet. Uitzondering : een
           vijand die eerder al aan dit nummer hing. copy : onze kopie van dezelfde vijand, die dan plaatsmaakt. Heeft onze eigen
           vijand andere wapens, dan maakt hij een keer plaats voor de kopie : zo zien beide spelers hetzelfde. */
        bool TryPair(Remote& r, const float pos[3], Mob* copy = nullptr) {
            Mob* best = nullptr;
            float bestScore = 0.0f;
            for (Mob& m : s_Mobs) {
                const bool again = m.m_Was == r.m_Number;
                if (m.m_Role != Role::Own || (m.m_Number != 0 && !again) || m.m_LastLife == 0 || m.m_SeenUs != s_NowUs
                    || std::strcmp(m.m_Name, r.m_Name) != 0)
                    continue;
                if (!m.m_GearRead && s_NowUs - m.m_SinceUs < FreshUs)
                    continue; /* eerst zijn wapens weten */
                const float d = Distance(m.m_Pos, pos);
                if (!again && d > rules::PairRadius)
                    continue;
                /* Na een onderbreking : dezelfde weer. Anders eerst die met dezelfde wapens, dan de dichtstbijzijnde. */
                const float score = again ? -1.0f : SameWeapons(m.m_Gear, r.m_Gear) ? d : rules::PairRadius + d;
                if (best == nullptr || score < bestScore) {
                    best = &m;
                    bestScore = score;
                }
            }
            if (best == nullptr)
                return false;
            if (bestScore >= rules::PairRadius && !r.m_Swapped && !SameWeapons(best->m_Gear, r.m_Gear)
                && (copy != nullptr || (CopyFits(r, pos) && Create(r, pos, false)))) {
                r.m_Swapped = true;
                Remove(*best, "andere wapens dan bij de partner, maakt plaats voor de kopie");
                return true;
            }
            if (best->m_Number != 0)
                SayGoodbye(*best, best->m_Number, rules::Gone); /* bij de partner is het weer zijn eigen vijand */
            DropNumber(*best);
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

        bool Recent(std::uint64_t atUs) { return atUs != 0 && s_NowUs - atUs < rules::FightUs; }

        /* Hoe zwaar telt een vijand op deze plek (night_rules::Weigh) ? */
        rules::Weight WeighAt(const char* name, const float pos[3], bool fighting) {
            float nearest = Distance(pos, s_PlayerPos);
            coop::session::Sample prev, last;
            std::uint64_t updates = 0;
            if (coop::session::g_Remote.Snapshot(prev, last, updates)) {
                const float partner[3] = { last.m_Mtx[3], last.m_Mtx[7], last.m_Mtx[11] };
                nearest = std::fmin(nearest, Distance(pos, partner));
            }
            if (coop::players::Many()) {
                const auto stage = coop::game::ReadLoadedStage();
                coop::players::Spot spot;
                for (int i = 0; i < coop::players::Max; i++)
                    if (coop::players::g_Table.SpotAt(i, stage.m_Key, coop::clock::NowMs(), spot))
                        nearest = std::fmin(nearest, Distance(pos, spot.m_Pos));
            }
            return rules::Weigh(name, fighting, nearest);
        }

        /* Is er plek voor deze kopie ? Bij een volle lijst gaat de kopie weg die het minst telt. */
        bool MakeRoom(const Remote& r, const float pos[3], bool mayMakeRoom) {
            static rules::Slot slots[MaxMobs]; /* spelthread */
            for (int i = 0; i < MaxMobs; i++) {
                const Mob& m = s_Mobs[i];
                slots[i] = {};
                /* Een kopie die al weggaat of mislukt is telt niet mee. */
                slots[i].m_Copy = m.m_Created && (HasActor(m) || m.m_Role == Role::Creating);
                if (!slots[i].m_Copy)
                    continue;
                const Remote* own = FindRemote(m.m_Number);
                slots[i].m_Fixed = m.m_Role == Role::Creating || m.m_LastLife == 0;
                slots[i].m_Weight = WeighAt(m.m_Name, m.m_Pos,
                    Recent(m.m_FightUs) || (own != nullptr && (own->m_Fighting || Recent(own->m_FightUs))));
            }
            const int who = rules::WhoYields(slots, WeighAt(r.m_Name, pos, r.m_Fighting || Recent(r.m_FightUs)));
            if (who == rules::Room || who == rules::NoRoom)
                return who == rules::Room;
            if (!mayMakeRoom)
                return false;
            Mob& m = s_Mobs[who];
            if (m.m_Role == Role::Own && m.m_Number != 0)
                SayGoodbye(m, m.m_Number, rules::Gone);
            if (Remote* own = FindRemote(m.m_Number))
                own->m_NotBeforeUs = s_NowUs + YieldUs;
            Remove(m, "lijst vol, kopie maakt plaats voor een belangrijker vijand");
            return true;
        }

        /* false : geen plek of geweigerd. */
        bool Create(Remote& r, const float pos[3], bool mayMakeRoom) {
            Mob* m = FreeMob() != nullptr && MakeRoom(r, pos, mayMakeRoom) ? FreeMob() : nullptr;
            if (m == nullptr) {
                WhyNot(r, "nog geen kopie : er staan er hier al genoeg", pos);
                return false; /* later opnieuw */
            }
            coop::game::EnemyGear gear = r.m_Gear;
            if (const char* weapon = rules::DefaultWeapon(r.m_Name); weapon != nullptr && std::strcmp(gear.m_Items[0], "None") == 0)
                std::strncpy(gear.m_Items[0], weapon, coop::game::EnemyGear::Length - 1);
            if (!coop::game::RequestCreateEnemy(r.m_Name, pos, gear, m->m_Handle)) {
                /* Heeft het spel de aanvraag toch al aan de plek gehangen, dan die plek niet hergebruiken. */
                if (m->m_Handle.m_Unit != 0) {
                    m->m_Role = Role::Dead;
                    m->m_Created = true;
                } else {
                    *m = Mob {};
                }
                r.m_Done = true;
                LogMob(r.m_Name, r.m_Number, "kopie GEWEIGERD door het spel", pos);
                return false;
            }
            m->m_Role = Role::Creating;
            m->m_Created = true;
            m->m_Number = r.m_Number;
            m->m_SinceUs = s_NowUs;
            std::memcpy(m->m_Name, r.m_Name, sizeof(m->m_Name));
            std::memcpy(m->m_Pos, pos, sizeof(m->m_Pos));
            LogMob(r.m_Name, r.m_Number, "kopie aangevraagd", pos);
            LogGear(r.m_Number, r.m_Name, gear);
            r.m_WhyNot = nullptr;
            return true;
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
                    WhyNot(r, "nog geen kopie : te ver van onze speler", pos);
                    continue;
                }
                if ((wait && s_NowUs - r.m_FirstUs < rules::CreateWaitUs) || s_NowUs < r.m_NotBeforeUs)
                    continue;
                if (bonesGone && rules::IsBone(r.m_Name))
                    WhyNot(r, "nog geen kopie : hier is het dag", pos);
                else
                    Create(r, pos, true);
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
                    Note(m.m_Number);
                    m.m_SentUs = 0;
                    LogMob(m.m_Name, m.m_Number, "gemeld aan de partner", m.m_Pos);
                }
                /* Net uit de lijst : adres niet meer lezen, Scan beslist zo of hij weg is. */
                if (m.m_SeenUs != s_NowUs || (m.m_SentUs != 0 && s_NowUs - m.m_SentUs < rules::AnnounceUs))
                    continue;
                float mtx[12];
                coop::game::GetActorMtx(m.m_Actor, mtx);
                if (Send(m.m_Number, m.m_Name, rules::Alive, m.m_LastLife < 0 ? 0 : m.m_LastLife, mtx, m.m_Gear))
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
                    if (killed && m.m_Was != 0 && m.m_Was != number)
                        SayGoodbye(m, m.m_Was, rules::Killed);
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
                if (Adoptable(m))
                    Release(m, "partner weg, kopie blijft en is nu van ons"); /* komt hij terug, dan koppelt TryPair hem weer (m_Was) */
                else if (m.m_Role == Role::Creating || m.m_Role == Role::Copy)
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
            auto peer = coop::players::WorldScope(stage);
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
                /* Met meer spelers kan de maat wisselen terwijl iedereen er nog is : dan blijft alles staan, en wie echt weg is
                   valt vanzelf stil (SilenceUs). */
                const bool swapped = s_KnownTrack != 0 && peer.m_PeerTrack != 0 && coop::players::Many();
                s_KnownTrack = peer.m_PeerTrack;
                if (!swapped)
                    OnPartnerChange();
            }
            s_Scope = peer;
        }

        /* ---- Meting voor de testbouw ---- */

#ifdef COOP_TEST_KIT
        /* Welke Enemy_* hebben HashId 0, hoe lang leven ze, en wat gebeurt er bij dageraad ? Werkt ook
           zonder partner. Namen uit night_rules met een kaartnummer staan er ook bij : dan klopt onze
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
        if (coop::game::WorldState world; coop::game::ReadWorld(world))
            s_Time = world.m_Time;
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
        const bool bonesGone = rules::BonesGone(s_Time);
        CleanAdopted(bonesGone);
        const int localId = coop::session::g_LocalId;
        if (s_Scope.m_PeerTrack == 0 || localId <= 0 || localId > 255)
            return;
        const int partnerId = coop::session::g_Remote.Id();
        /* Met meer spelers op volgorde van nummer : de eerste meldt, de tweede koppelt en meldt de rest, dan de derde. */
        const int before = coop::players::Many() ? coop::players::Before(localId) : rules::WeWaitAndPair(localId, partnerId);
        UpdateRemotes(bonesGone, before != 0); /* eerst koppelen, dan pas de rest zelf melden */
        SendFarewells();
        AnnounceOwn(before > 1 ? before * rules::PairWindowUs : rules::AnnounceWaitUs(before, 0));
    }

    bool Number(coop::game::ActorInfo& info) {
        if (info.m_HashId != 0 || info.m_Name == nullptr
            || std::strncmp(info.m_Name, "Enemy_", 6) != 0)
            return false;
        for (const Mob& m : s_Mobs)
            if (HasActor(m) && m.m_Number != 0 && m.m_Actor == info.m_Actor && SameActor(m)) {
                info.m_HashId = m.m_Number;
                return true;
            }
        return false;
    }

    void NoteSequence(std::uint32_t number, const char* sequence) {
        if (Remote* r = FindRemote(number)) {
            const bool before = r->m_Fighting;
            r->m_Fighting = coop::aggro_rules::IsFightSequence(sequence);
            if (before || r->m_Fighting)
                r->m_FightUs = s_NowUs;
        }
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
