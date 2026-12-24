#include "warp.hpp"
#include "tpa.hpp"
#include "transfers.hpp"

#include "anim_state.hpp"
#include "clock.hpp"
#include "config.hpp"
#include "cutscene.hpp"
#include "flags.hpp"
#include "game.hpp"
#include "hold_button.hpp"
#include "notify.hpp"
#include "partner_ui_text.hpp"
#include "saves.hpp"
#include "session.hpp"
#include "status.hpp"

#include "lib.hpp"
#include <lib/log/logger_mgr.hpp>
#include <lib/util/sys/modules.hpp>

#include <cmath>
#include <cstdio>
#include <cstring>
#include <initializer_list>
#include "net_probe.hpp"

using coop::config::Tr;

/* Meldingen worden bewust afgekapt (balk van max. 46 tekens). */
#pragma GCC diagnostic ignored "-Wformat-truncation"

namespace coop::warp {

    namespace {

        /*
         * Adresses 1.9.0 citees par botw-coop (docs/reverse-engineering.md, « Moving Link (warp) »),
         * CONTROLEES a chaque teleportation : la position lue au bout de la chaine doit etre celle
         * de Link (a 1 m pres), sinon rien n'est ecrit.
         * - corps Havok de Link : deux chaines, voir HavokBody() ;
         * - matrice de l'acteur : Actor+0x398 (deja utilisee par le plugin) ;
         * - copie de position de PlayerInfo : +0x88 (deja utilisee) ;
         * - hauteurs de depart de chute du joueur : Player+0x860 et Player+0x20d0.
         */
        constexpr std::uintptr_t HavokRoot = 0x1dbfdf0;
        constexpr std::uintptr_t Actor_Mtx = 0x398;
        constexpr std::uintptr_t PlayerInfo_Pos = 0x88;
        constexpr std::uintptr_t Player_FallStartA = 0x860;
        constexpr std::uintptr_t Player_FallStartB = 0x20d0;

        constexpr std::uint64_t ButtonStickL = 0x10;   /* nn::hid : bit 4 (tools/drive.py, « LS ») */
        constexpr float BehindPartnerM = 1.2f;
        constexpr float MaxDistance = 250.0f;
        constexpr int HoldFrames = 10;                  /* ecritures repetees apres la teleportation */

        int s_HoldLeft = 0;
        std::uint64_t s_HoldTrack = 0; /* 0 pour un placement local */
        float s_Target[3] = {};

        /*
         * Het verzoek om naar de partner te gaan. Het blijft staan tijdens laden, reizen en springen, en stopt pas als
         * Link er is, na twee mislukkingen, na m_Until, of als de speler het afbreekt. Het geldt alleen voor de partner
         * van het begin : die zei ja.
         */
        constexpr std::uint64_t PeerGoneMs = 30000;     /* zo lang mag de verbinding met hem weg zijn */
        constexpr std::uint64_t PeerSteadyMs = 500;     /* zo lang moet hij al op de grond staan */
        constexpr std::uint64_t RetryMs = 3000;
        constexpr int MaxTravels = 3;
        struct Request {
            bool m_Active = false;
            int m_Peer = 0;
            std::uint32_t m_Byes = 0;           /* net_probe::g_Byes van het begin : daarna is hij misschien een ander */
            std::uint32_t m_SaveLoads = 0;      /* saves::ReadEvents().m_Loaded van het begin */
            bool m_ForCutscene = false;         /* niemand zei ja : niet wachten op een partner die wegvalt */
            char m_Invite[32] = {};             /* alleen op uitnodiging naar deze kaart, zonder ja voor ergens anders */
            std::uint64_t m_Since = 0, m_Until = 0;
            std::uint64_t m_NextTry = 0;
            std::uint64_t m_PeerGoneSince = 0;  /* 0 : hij is er */
            std::uint64_t m_PeerOkSince = 0;    /* 0 : hij staat niet op de grond */
            int m_Fails = 0;
            int m_Travels = 0;
            const char* m_Reason = nullptr;     /* waarop we wachten */
            std::uint64_t m_ReasonSince = 0;
            bool m_ReasonLogged = false;
            const char* m_Told = nullptr;       /* laatst getoonde reden */
            std::uint64_t m_ToldAt = 0;
        };
        Request s_Req;

        void DropRequest(const char* why, const char* message = nullptr) {
            if (!s_Req.m_Active)
                return;
            Logging.Log("[botw-coop] teleportverzoek : klaar na %lu ms, %s", coop::clock::NowMs() - s_Req.m_Since, why);
            s_Req = {};
            if (message != nullptr)
                coop::notify::Post(message);
        }

        /* Een sprong of reis van het verzoek mislukte : een keer opnieuw, daarna een melding. */
        void RequestFailed(const char* why) {
            if (!s_Req.m_Active)
                return;
            s_Req.m_Fails++;
            Logging.Log("[botw-coop] teleportverzoek : mislukking %d, %s", s_Req.m_Fails, why);
            if (s_Req.m_Fails >= 2) {
                DropRequest("twee keer mislukt", Tr("Lukt niet: partner moet op open grond staan", "Failed: partner must stand on open ground"));
                return;
            }
            s_Req.m_NextTry = coop::clock::NowMs() + RetryMs;
            s_Req.m_PeerOkSince = 0;
        }

        /* Het kan even niet : onthouden waarom, en het zeggen als het langer dan een seconde duurt. */
        void WaitFor(const char* reason) {
            const std::uint64_t now = coop::clock::NowMs();
            if (s_Req.m_Reason == nullptr || std::strcmp(s_Req.m_Reason, reason) != 0) {
                s_Req.m_Reason = reason;
                s_Req.m_ReasonSince = now;
                s_Req.m_ReasonLogged = false;
            }
            if (now - s_Req.m_ReasonSince < 1000)
                return;
            if (!s_Req.m_ReasonLogged) {
                s_Req.m_ReasonLogged = true;
                Logging.Log("[botw-coop] teleportverzoek : wacht, %s", reason);
            }
            const bool same = s_Req.m_Told != nullptr && std::strcmp(s_Req.m_Told, reason) == 0;
            if (s_Req.m_ToldAt != 0 && now - s_Req.m_ToldAt < (same ? 60000u : 10000u))
                return;
            s_Req.m_Told = reason;
            s_Req.m_ToldAt = now;
            char msg[64];
            std::snprintf(msg, sizeof(msg), Tr("Teleport wacht: %s", "Teleport waits: %s"), reason);
            coop::notify::Post(msg);
        }

        template<typename T>
        bool ReadAt(std::uintptr_t addr, T& out) {
            if (addr < 0x1000)
                return false;
            std::memcpy(&out, reinterpret_cast<const void*>(addr), sizeof(T));
            return true;
        }

        float Dist(const float a[3], const float b[3]) {
            const float dx = a[0] - b[0], dy = a[1] - b[1], dz = a[2] - b[2];
            return std::sqrt(dx * dx + dy * dy + dz * dz);
        }

        /* Suit une chaine de pointeurs ; 0 si un maillon est nul ou illisible. */
        std::uintptr_t Follow(std::uintptr_t p, std::initializer_list<std::uintptr_t> offsets) {
            for (const auto off : offsets) {
                if (p < 0x1000 || !coop::game::CanReadMemory(p + off, 8) || !ReadAt(p + off, p))
                    return 0;
            }
            return p < 0x1000 ? 0 : p;
        }

        /*
         * Corps Havok de Link (hkpRigidBody). D'apres botw-coop (player.cpp, offsets.hpp) :
         * - depuis l'acteur : [[[Acteur+0x578]+0x80]+0x410] ;
         * - globale : [[[main+0x1dbfdf0]+0xf0]+0xd28] + 0x5e0 - 0x1c0 (le +0x5e0 de cette chaine est
         *   la position du corps, qui est a +0x1c0 dans le corps) ;
         * - position (translation de la transformation du mouvement) +0x1c0, vitesse lineaire +0x270,
         *   vtable main+0x1b87b20.
         * Retenu seulement si la position lue est celle de Link a 1 m pres (la chaine globale passe par
         * une table remplie dans l'ordre de chargement : dans l'essai wp2 elle menait ailleurs).
         */
        constexpr std::uintptr_t Body_Pos = 0x1c0, Body_Vel = 0x270, BodyVtable = 0x1b87b20;
        bool s_VtableOk = false;

        std::uintptr_t HavokBody(const coop::game::PlayerState& st, int& which) {
            const auto base = exl::util::GetMainModuleInfo().m_Total.m_Start;
            std::uintptr_t global = Follow(base, { HavokRoot, 0xf0, 0xd28 });
            if (global != 0)
                global += 0x5e0 - Body_Pos;
            const std::uintptr_t candidates[2] = { Follow(st.m_PlayerActor, { 0x578, 0x80, 0x410 }), global };
            for (int i = 0; i < 2; i++) {
                float pos[3] = {};
                std::uintptr_t vt = 0;
                const bool readable = candidates[i] != 0 && coop::game::CanReadMemory(candidates[i], Body_Vel + 12);
                if (readable) {
                    ReadAt(candidates[i], vt);
                    ReadAt(candidates[i] + Body_Pos, pos);
                }
                const bool vtOk = vt == base + BodyVtable;
                static int s_Logged = 0;
                if (s_Logged++ < 8)
                    Logging.Log("[botw-coop] teleportatie : keten %s -> %lx, vtable %s, positie (%.2f, %.2f, %.2f)",
                        i == 0 ? "actor" : "globaal", candidates[i], vtOk ? "verwacht" : "ANDERS",
                        static_cast<double>(pos[0]), static_cast<double>(pos[1]), static_cast<double>(pos[2]));
                /* Zwemmend zit het lichaam een stuk boven of onder de acteur : in de hoogte ruimer, met de goede vtable. */
                const float bx = pos[0] - st.m_Pos[0], bz = pos[2] - st.m_Pos[2];
                const bool upright = vtOk && bx * bx + bz * bz <= 1.0f && std::fabs(pos[1] - st.m_Pos[1]) <= 3.0f;
                if (readable && (upright || Dist(pos, st.m_Pos) <= 1.0f)) {
                    which = i;
                    s_VtableOk = vtOk;
                    return candidates[i];
                }
            }
            return 0;
        }

        std::uintptr_t s_Body = 0;

        /*
         * Verre sprong (NIET gemeten in het spel) : partner op 250 tot 1100 m, in een keer
         * recht naar hem toe. Tussen twee reispunten ligt hooguit 1044 m (tools/travel_gaps.py). De grond daar is dan
         * vaak nog niet geladen. Daarom :
         * - Hold : elk beeld op het doel gezet, tot het terrein er is en het spel FarSteadyMs lang nergens op wacht. Het
         *   spel zet zichzelf stil (reden 9, game::PauseReasons) zolang rotsen en gebouwen op 200 m rond Link ontbreken.
         *   De lader volgt de camera, en die staat dan misschien ook stil : daarom sturen wij hem zelf naar het doel.
         *   Een open menu houdt Link ook vast.
         * - Guard (ook na een korte teleport) : zakt hij daarna steil naar beneden, dan was er toch geen grond : nog een
         *   keer, nu precies op de plek van de partner, en anders terug naar het vertrekpunt. Zolang telt een val niet mee.
         * - Terug wordt hij ook vastgehouden tot er grond is. Komt die niet, dan reist hij naar een reispunt (Rescue) ;
         *   zonder grond loslaten doen we nooit.
         * De partner mag intussen weglopen of wegvallen : het doel blijft staan. Een andere speleracteur (laden, dood)
         * stopt alles.
         */
        constexpr float FarMaxDistance = 1100.0f;
        constexpr std::uint64_t FarMinHoldMs = 1500;    /* het spel eerst de kans geven om het laden te melden */
        constexpr std::uint64_t FarSteadyMs = 1000;
        constexpr std::uint64_t FarTimeoutMs = 45000, FarBackTimeoutMs = 20000;
        constexpr std::uint64_t FarGuardMs = 8000, ShortGuardMs = 3000;
        constexpr std::uint64_t FarOwnMs = 1000;        /* zo lang kan de houding van voor de sprong nog blijven hangen */
        constexpr std::uint64_t FarNoBodyMs = 3000;     /* Havok-lichaam zoek : daarna naar een reispunt */
        constexpr std::uint64_t FarEventSteadyMs = 10000;   /* tijdens een filmpje : het spel meldt ontbrekende grond dan niet */
        constexpr float FarFallM = 8.0f, FarAsideM = 3.0f;
        constexpr float FarSunkM = 3.0f;                /* zo diep onder het doel staan : door de bodem gezakt */

        struct FarJump {
            enum Phase { None, Hold, Guard } m_Phase = None;
            std::uintptr_t m_Actor = 0;
            float m_From[3] = {};       /* vertrekpunt */
            float m_Exact[3] = {};      /* waar de partner zelf stond */
            float m_Target[3] = {};
            bool m_Retried = false;
            bool m_Back = false;        /* mislukt : op weg terug naar m_From */
            bool m_Request = false;     /* hoort bij s_Req */
            bool m_Short = false;       /* begon als korte teleport */
            bool m_Outside = true;      /* buitenwereld : terrein en lader tellen mee */
            std::uint64_t m_NoBodySince = 0;
            std::uint64_t m_NextRescue = 0;
            bool m_SawLoading = false;
            bool m_Gap = false;         /* de wereld was even niet klaar */
            std::uint64_t m_Since = 0;
            std::uint64_t m_ClearSince = 0; /* 0 : het spel staat stil */
            int m_Life = -1;
        };
        FarJump s_Far;

        /*
         * Voyage lointain : au-dela de MaxDistance, voyage du jeu (chargement) vers le sanctuaire ou la
         * tour le plus proche du partenaire, puis, une fois le monde charge, teleportation courte s'il
         * est a portee. Points : config::GetTravelPoint (tools/build_travel_points.py).
         */
        constexpr std::uint64_t TravelNoLoadMs = 30000;   /* pas de chargement vu : le jeu a ignore la demande */
        constexpr std::uint64_t TravelSettleMs = 4000;    /* monde pret depuis 4 s avant la teleportation courte */
        bool s_Travelling = false;
        bool s_TravelSawLoading = false;

        /*
         * Creatures divines « samen » : quand le partenaire est dans une Creature divine et Link pas,
         * le maintien du clic du stick gauche fait entrer Link dans la meme Creature (changement de
         * scene du jeu, points d'entree d'apres les essais rn1-rn4 : Entrance_1, StartDemoEnter pour
         * Vah Naboris), puis teleportation courte vers le partenaire s'il est a portee.
         */
        struct Beast { const char* m_Map; const char* m_Entry; const char* m_Name; };
        constexpr Beast Beasts[] = {
            { "MainFieldDungeon/RemainsWind", "Entrance_1", "Vah Medoh" },
            { "MainFieldDungeon/RemainsWater", "Entrance_1", "Vah Ruta" },
            { "MainFieldDungeon/RemainsFire", "Entrance_1", "Vah Rudania" },
            { "MainFieldDungeon/RemainsElectric", "StartDemoEnter", "Vah Naboris" },
        };

        /* Samen een heiligdom doen (wens 21-12-2026) : zit de partner in een heiligdom ("CDungeon/DungeonNNN", ook die
           van de DLC), dan dezelfde uitnodiging als bij een Goddelijk Beest. Ingang "Entrance_1" : staat voor alle
           heiligdommen in Map/CDungeon/Static.smubin ; zo getest met goto_tp 9100+n (NOTES, sh2/sh4). */
        char s_ShrineMap[32] = {};
        char s_ShrineName[32] = {};
        Beast s_Shrine { s_ShrineMap, "Entrance_1", s_ShrineName };

        const Beast* FindBeast(const char* stage) {
            for (const Beast& b : Beasts)
                if (std::strcmp(stage, b.m_Map) == 0)
                    return &b;
            constexpr const char Prefix[] = "CDungeon/Dungeon";
            constexpr std::size_t PrefixLen = sizeof(Prefix) - 1;
            if (std::strncmp(stage, Prefix, PrefixLen) == 0 && std::strlen(stage) < sizeof(s_ShrineMap)) {
                std::snprintf(s_ShrineMap, sizeof(s_ShrineMap), "%s", stage);
                std::snprintf(s_ShrineName, sizeof(s_ShrineName), Tr("heiligdom %s", "shrine %s"), stage + PrefixLen);
                return &s_Shrine;
            }
            return nullptr;
        }

        /* Creature divine du partenaire si Link n'y est pas (nullptr sinon). */
        const Beast* PartnerBeastElsewhere() {
            char remote[64];
            if (!coop::session::g_Remote.RemoteStage(remote))
                return nullptr;
            const Beast* b = FindBeast(remote);
            if (b == nullptr)
                return nullptr;
            char local[64];
            if (coop::game::ReadStageKey(local) && std::strcmp(local, remote) == 0)
                return nullptr;
            return b;
        }

        /* Proef van het Zwaard ("AocField/A-1"...) : wij of de partner erin, dan geen teleport (met melding). */
        bool RefuseSwordTrial() {
            constexpr const char Prefix[] = "AocField/";
            constexpr std::size_t PrefixLen = sizeof(Prefix) - 1;
            char stage[64];
            if (coop::game::ReadStageKey(stage) && std::strncmp(stage, Prefix, PrefixLen) == 0) {
                coop::notify::Post(Tr("Teleport kan niet in de Proef van het Zwaard", "No teleport in the Trial of the Sword"));
                return true;
            }
            if (coop::session::g_Remote.RemoteStage(stage) && std::strncmp(stage, Prefix, PrefixLen) == 0) {
                coop::notify::Post(Tr("Partner is in de Proef van het Zwaard", "Partner is in the Trial of the Sword"));
                return true;
            }
            return false;
        }

        std::uint64_t s_TravelSince = 0;
        std::uint64_t s_TravelReadySince = 0;
        int s_TravelIndex = -1;

        /* Is dit reispunt op de kaart van deze speler ontdekt ? Onleesbare vlag : nee. */
        bool IsDiscovered(const coop::config::TravelPoint& t) {
            char flag[32];
            const auto on = [&](const char* prefix, const char* number) {
                std::snprintf(flag, sizeof(flag), "%s%s", prefix, number);
                const int value = coop::flags::Query(coop::flags::Crc32(flag));
                return value >= 0 && (value & 1) != 0;
            };
            constexpr const char Shrine[] = "StartPos_CDungeon", Tower[] = "StartPos_Tower";
            if (std::strncmp(t.m_StartPos, Shrine, sizeof(Shrine) - 1) == 0) {
                const char* number = t.m_StartPos + sizeof(Shrine) - 1;
                return on("Open_Dungeon", number) || on("Enter_Dungeon", number);
            }
            if (std::strncmp(t.m_StartPos, Tower, sizeof(Tower) - 1) == 0)
                return on("MapTower_", t.m_StartPos + sizeof(Tower) - 1);
            return false;
        }

        /* Point de voyage le plus proche de `pos` a plus de minFromLink metres de Link (-1 si aucun). */
        int NearestTravelPoint(const float pos[3], const float link[3], float minFromLink, float& dist, bool discovered = false) {
            int best = -1;
            dist = 0.0f;
            const int n = coop::config::g_TravelPointCount.load(std::memory_order_acquire);
            for (int i = 0; i < n; i++) {
                const auto* t = coop::config::GetTravelPoint(i);
                if (t == nullptr || Dist(t->m_Pos, link) < minFromLink)
                    continue;
                const float d = Dist(t->m_Pos, pos);
                if ((best < 0 || d < dist) && (!discovered || IsDiscovered(*t))) {
                    best = i;
                    dist = d;
                }
            }
            return best;
        }

        /* Reispunt bij `pos` : een ontdekt punt, behalve als alleen een onontdekt punt binnen `reach` van `pos` ligt. */
        int BestTravelPoint(const float pos[3], float reach, float& dist, bool& known) {
            float knownDist = 0.0f, anyDist = 0.0f;
            const int k = NearestTravelPoint(pos, pos, 0.0f, knownDist, true);
            const int a = NearestTravelPoint(pos, pos, 0.0f, anyDist);
            known = k >= 0 && (knownDist <= reach || anyDist > reach);
            dist = known ? knownDist : anyDist;
            Logging.Log("[botw-coop] reis : ontdekt punt %d op %.0f m, dichtstbijzijnde %d op %.0f m -> %s", k,
                static_cast<double>(knownDist), a, static_cast<double>(anyDist), known ? "ontdekt" : "onontdekt");
            return known ? k : a;
        }

        void TravelStarted(int index) {
            s_Travelling = true;
            s_TravelSawLoading = false;
            s_TravelSince = coop::clock::NowMs();
            s_TravelReadySince = 0;
            s_TravelIndex = index;
        }

        bool StartTravel(int index, const float link[3], const char* why) {
            const auto* t = coop::config::GetTravelPoint(index);
            if (t == nullptr || !coop::game::ChangeStage(t->m_Map, t->m_StartPos)) {
                Logging.Log("[botw-coop] reis : verzoek onmogelijk (punt %d)", index);
                return false;
            }
            TravelStarted(index);
            Logging.Log("[botw-coop] reis (%s) : %s %s, punt (%.1f, %.1f, %.1f), op %.0f m van Link", why, t->m_Map, t->m_StartPos,
                static_cast<double>(t->m_Pos[0]), static_cast<double>(t->m_Pos[1]), static_cast<double>(t->m_Pos[2]),
                static_cast<double>(Dist(t->m_Pos, link)));
            return true;
        }

        /* Suivi d'un voyage en cours ; true tant qu'il faut laisser le reste de OnFrame de cote. Het verzoek (s_Req)
           blijft staan en gaat na aankomst vanzelf verder. */
        bool FollowTravel(bool ready, const coop::game::PlayerState& st) {
            if (!s_Travelling)
                return false;
            const std::uint64_t now = coop::clock::NowMs();
            if (!ready) {
                if (!s_TravelSawLoading)
                    Logging.Log("[botw-coop] reis : laden begonnen (%lu ms na het verzoek)", now - s_TravelSince);
                s_TravelSawLoading = true;
                s_TravelReadySince = 0;
                s_HoldLeft = 0;
                return true;
            }
            if (s_TravelSawLoading && s_TravelReadySince == 0 && s_Far.m_Phase != FarJump::None) {
                if (s_Far.m_Actor == st.m_PlayerActor && Dist(st.m_Pos, s_Far.m_Target) < 30.0f) {
                    /* Noodreis : dat was geen laden maar een hapering. Link blijft vast. */
                    s_TravelSawLoading = false;
                    return false;
                }
                s_Far = {};
            }
            if (!s_TravelSawLoading) {
                if (now - s_TravelSince > TravelNoLoadMs) {
                    Logging.Log("[botw-coop] reis : geen laadbeurt in %lu ms, verzoek genegeerd door het spel", now - s_TravelSince);
                    s_Travelling = false;
                    RequestFailed("het spel weigerde de reis");
                }
                return false;
            }
            if (s_TravelReadySince == 0) {
                s_TravelReadySince = now;
                const auto* t = coop::config::GetTravelPoint(s_TravelIndex);
                Logging.Log("[botw-coop] reis : aangekomen op (%.1f, %.1f, %.1f), op %.1f m van het doelpunt, %lu ms na het verzoek",
                    static_cast<double>(st.m_Pos[0]), static_cast<double>(st.m_Pos[1]), static_cast<double>(st.m_Pos[2]),
                    static_cast<double>(t != nullptr ? Dist(st.m_Pos, t->m_Pos) : -1.0f), now - s_TravelSince);
                return true;
            }
            if (now - s_TravelReadySince < TravelSettleMs)
                return true;
            s_Travelling = false;
            if (s_Req.m_Active && s_Req.m_Until < now + 60000)
                s_Req.m_Until = now + 60000;
            return false;
        }

#ifdef COOP_REMOTE_PAD
        bool s_DebugTravelRequested = false;
#endif

        /* Ecrit la position ; false si une verification echoue (rien n'est alors ecrit). */
        bool Place(const coop::game::PlayerState& st, const float target[3], bool firstWrite) {
            if (firstWrite) {
                int which = -1;
                s_Body = HavokBody(st, which);
                if (s_Body == 0) {
                    Logging.Log("[botw-coop] teleportatie : Havok-lichaam van Link niet gevonden, geannuleerd (er wordt niets geschreven)");
                    return false;
                }
                Logging.Log("[botw-coop] teleportatie : Havok-lichaam gevonden via keten %s", which == 0 ? "actor" : "globaal");
            }
            const auto body = s_Body;
            if (body == 0)
                return false;
            std::memcpy(reinterpret_cast<void*>(body + Body_Pos), target, 12);
            /* Vitesse a zero (sinon Link garde sa vitesse de chute), seulement si la vtable est
               celle d'un hkpRigidBody : on est alors sur du decalage de la vitesse. */
            if (s_VtableOk) {
                const float zero[3] = { 0, 0, 0 };
                std::memcpy(reinterpret_cast<void*>(body + Body_Vel), zero, 12);
            }
            float* mtx = reinterpret_cast<float*>(st.m_PlayerActor + Actor_Mtx);
            mtx[3] = target[0];
            mtx[7] = target[1];
            mtx[11] = target[2];
            std::memcpy(reinterpret_cast<void*>(st.m_PlayerInfo + PlayerInfo_Pos), target, 12);
            /* Hauteurs de depart de chute : seulement si elles ressemblent a une hauteur (a 300 m
               de Link), pour ne pas ecrire n'importe ou si le decalage etait faux. */
            for (const auto off : { Player_FallStartA, Player_FallStartB }) {
                float h = 0;
                if (ReadAt(st.m_PlayerActor + off, h) && std::fabs(h - st.m_Pos[1]) < 300.0f)
                    *reinterpret_cast<float*>(st.m_PlayerActor + off) = target[1];
            }
            return true;
        }

        /* Een val telt niet mee : de beginhoogte van de val schuift mee omlaag (zelfde controle als in Place). */
        void ForgetFall(const coop::game::PlayerState& st) {
            for (const auto off : { Player_FallStartA, Player_FallStartB }) {
                float h = 0;
                if (ReadAt(st.m_PlayerActor + off, h) && h > st.m_Pos[1] && h - st.m_Pos[1] < 300.0f)
                    *reinterpret_cast<float*>(st.m_PlayerActor + off) = st.m_Pos[1];
            }
        }

        /* s_Body is nog steeds een hkpRigidBody (vtable). */
        bool BodyStillThere() {
            std::uintptr_t vt = 0;
            return coop::game::CanReadMemory(s_Body, Body_Vel + 12) && ReadAt(s_Body, vt)
                && vt == exl::util::GetMainModuleInfo().m_Total.m_Start + BodyVtable;
        }

        /* Zet Link op `target` en houd hem daar vanaf nu vast. */
        void FarHold(const coop::game::PlayerState& st, const float target[3]) {
            int which = -1;
            if (const auto body = HavokBody(st, which); body != 0)
                s_Body = body;
            std::memcpy(s_Far.m_Target, target, sizeof(s_Far.m_Target));
            if (BodyStillThere())
                Place(st, s_Far.m_Target, false);
            s_Far.m_Phase = FarJump::Hold;
            s_Far.m_SawLoading = false;
            s_Far.m_Gap = false;
            s_Far.m_Since = coop::clock::NowMs();
            s_Far.m_ClearSince = 0;
            s_Far.m_NoBodySince = 0;
        }

        /* De sprong is voorbij : geland of niet, het verzoek hoort het. */
        void FarEnd(bool landed, const char* why) {
            const bool request = s_Far.m_Request, there = landed && !s_Far.m_Back;
            s_Far = {};
            if (!request)
                return;
            if (there)
                DropRequest("geland bij de partner");
            else
                RequestFailed(why);
        }

        /* Bewaking na een korte teleport : `from` is waar Link heen terug kan. */
        void GuardShort(const coop::game::PlayerState& st, const float from[3], const float exact[3], bool outside) {
            s_Far = {};
            s_Far.m_Actor = st.m_PlayerActor;
            s_Far.m_Request = true;
            s_Far.m_Short = true;
            s_Far.m_Outside = outside;
            std::memcpy(s_Far.m_From, from, sizeof(s_Far.m_From));
            std::memcpy(s_Far.m_Exact, exact, sizeof(s_Far.m_Exact));
            std::memcpy(s_Far.m_Target, s_Target, sizeof(s_Far.m_Target));
            s_Far.m_Life = coop::status::g_LocalLife.load();
            s_Far.m_Phase = FarJump::Guard;
            s_Far.m_Since = coop::clock::NowMs();
        }

        bool StartFar(const coop::game::PlayerState& st, const float target[3], const float exact[3], const char* why) {
            /* Zo lang schrijven mag alleen in een lichaam dat zeker het goede is : vtable gecontroleerd. */
            int which = -1;
            if (HavokBody(st, which) == 0 || !s_VtableOk)
                return false;
            s_Far = {};
            s_Far.m_Actor = st.m_PlayerActor;
            std::memcpy(s_Far.m_From, st.m_Pos, sizeof(s_Far.m_From));
            std::memcpy(s_Far.m_Exact, exact, sizeof(s_Far.m_Exact));
            s_Far.m_Life = coop::status::g_LocalLife.load();
            FarHold(st, target);
            Logging.Log("[botw-coop] verre sprong (%s) : van (%.1f, %.1f, %.1f) naar (%.1f, %.1f, %.1f), %.0f m, leven %d", why,
                static_cast<double>(st.m_Pos[0]), static_cast<double>(st.m_Pos[1]), static_cast<double>(st.m_Pos[2]),
                static_cast<double>(target[0]), static_cast<double>(target[1]), static_cast<double>(target[2]),
                static_cast<double>(Dist(target, st.m_Pos)), s_Far.m_Life);
            return true;
        }

        /* Ook op het vertrekpunt geen grond, of niets om in te schrijven : het spel laten reizen. Link blijft vast tot het
           laden begint. */
        void Rescue(const coop::game::PlayerState& st, const char* why) {
            const std::uint64_t now = coop::clock::NowMs();
            if (s_Travelling || now < s_Far.m_NextRescue || coop::cutscene::IsEventActive())
                return;
            s_Far.m_NextRescue = now + 5000;
            float dist = 0.0f;
            bool known = false;
            const int i = BestTravelPoint(s_Far.m_From, FarMaxDistance * 100.0f, dist, known);
            const bool ok = i >= 0 && StartTravel(i, st.m_Pos, "noodreis");
            Logging.Log("[botw-coop] verre sprong : %s, noodreis naar punt %d -> %s", why, i, ok ? "gevraagd" : "GEWEIGERD");
            if (!ok) {
                coop::notify::Post(Tr("Blijf je hangen? Laad je laatste save", "Stuck? Load your last save"));
                return;
            }
            s_Far.m_Request = false;
            DropRequest("noodreis", Tr("Geen grond: je reist naar een veilig punt", "No ground: traveling to a safe place"));
        }

        /* Geen vaste grond op het doel : terug naar het vertrekpunt, en daar vast tot er wel grond is. */
        void FarFailed(const coop::game::PlayerState& st, const char* why) {
            const bool again = s_Far.m_Back;
            Logging.Log("[botw-coop] verre sprong : %s, %s", why, again ? "ook op het vertrekpunt : blijft vast" : "terug naar het vertrekpunt");
            s_Far.m_Back = true;
            FarHold(st, s_Far.m_From);
            if (again) {
                Rescue(st, why);
                return;
            }
            coop::notify::Post(s_Far.m_Request && s_Req.m_Fails == 0
                ? Tr("Geen grond: terug, ik probeer het nog eens", "No ground: going back, trying once more")
                : Tr("Teleport lukt niet: terug naar je oude plek", "Teleport failed: back to your old spot"));
        }

        /* Elk beeld ; true zolang Link wordt vastgehouden (de rest van OnFrame wacht dan). */
        bool FollowFar(bool ready, const coop::game::PlayerState& st) {
            if (s_Far.m_Phase == FarJump::None)
                return false;
            if (st.m_PlayerActor == 0) {
                /* Even geen speler te lezen : afwachten of dezelfde terugkomt. */
                s_Far.m_Gap = true;
                return true;
            }
            if (st.m_PlayerActor != s_Far.m_Actor) {
                Logging.Log("[botw-coop] verre sprong : andere speleracteur (laden of dood), gestopt");
                FarEnd(false, "laden of dood tijdens de sprong");
                return false;
            }
            const std::uint64_t now = coop::clock::NowMs();
            if (s_Far.m_Phase == FarJump::Guard) {
                if (!ready || s_HoldLeft > 0)  /* korte teleport : wordt nog neergezet */
                    return false;
                ForgetFall(st);
                if (s_Far.m_Outside)
                    coop::game::SteerWorldLoader(s_Far.m_Target);  /* tot de camera zeker bij Link is */
                if (coop::game::PauseReasons() != 0)
                    s_Far.m_Since = now;  /* het spel staat stil : hij kan nog niet vallen */
                const float dx = st.m_Pos[0] - s_Far.m_Target[0], dz = st.m_Pos[2] - s_Far.m_Target[2];
                const float down = s_Far.m_Target[1] - st.m_Pos[1], sideways = std::sqrt(dx * dx + dz * dz);
                const std::uint8_t state = coop::anim_state::Local();
                /* Zweven, klimmen, zwemmen of glijden : hij heeft zelf de leiding. */
                const bool own = now - s_Far.m_Since >= FarOwnMs && state != coop::anim_state::Ground && state != coop::anim_state::Guard
                    && state != coop::anim_state::Sneak && state != coop::anim_state::Fall;
                const bool falling = state == coop::anim_state::Fall;
                const bool aside = own || (!falling && sideways > FarAsideM && down < 2.0f);
                if (!own && down > FarFallM && sideways < down && !coop::cutscene::IsEventActive()) {
                    if (s_Far.m_Back || s_Far.m_Retried) {
                        FarFailed(st, "weer geen grond");
                    } else {
                        Logging.Log("[botw-coop] verre sprong : %.1f m omlaag, geen grond ; nog een keer op de plek van de partner",
                            static_cast<double>(down));
                        s_Far.m_Retried = true;
                        FarHold(st, s_Far.m_Exact);
                    }
                    return s_Far.m_Phase == FarJump::Hold;
                }
                if (!own && !falling && !s_Far.m_Retried && !s_Far.m_Back && down > FarSunkM && sideways < down
                    && now - s_Far.m_Since >= FarOwnMs && !coop::cutscene::IsEventActive()) {
                    Logging.Log("[botw-coop] verre sprong : %.1f m te laag geland ; nog een keer op de plek van de partner", static_cast<double>(down));
                    s_Far.m_Retried = true;
                    FarHold(st, s_Far.m_Exact);
                    return true;
                }
                if (aside || (!falling && now - s_Far.m_Since >= (s_Far.m_Short ? ShortGuardMs : FarGuardMs))) {
                    Logging.Log("[botw-coop] verre sprong : geland%s, %.1f m onder het doel, %s, leven %d -> %d",
                        s_Far.m_Back ? " op het vertrekpunt" : "", static_cast<double>(down), aside ? "loopt al" : "staat stil", s_Far.m_Life, coop::status::g_LocalLife.load());
                    FarEnd(true, "geen grond bij de partner");
                }
                return false;
            }
            s_HoldLeft = 0;
            if (!ready) {
                /* Nog dezelfde Link, maar het spel is bezig : niets schrijven. */
                s_Far.m_Gap = true;
                return true;
            }
            if (s_Far.m_Gap) {
                if (Dist(st.m_Pos, s_Far.m_Target) > 30.0f) {
                    Logging.Log("[botw-coop] verre sprong : het spel heeft Link zelf verplaatst, gestopt");
                    FarEnd(false, "door het spel verplaatst");
                    return false;
                }
                s_Far.m_Gap = false;
                s_Far.m_Since = now;
                s_Far.m_ClearSince = 0;
            }
            if (!BodyStillThere()) {
                /* Niets om in te schrijven : opnieuw opzoeken, en anders het spel laten reizen. */
                int which = -1;
                if (const auto body = HavokBody(st, which); body != 0 && s_VtableOk) {
                    s_Body = body;
                    Logging.Log("[botw-coop] verre sprong : nieuw Havok-lichaam gevonden");
                } else {
                    if (s_Far.m_NoBodySince == 0) {
                        s_Far.m_NoBodySince = now;
                        Logging.Log("[botw-coop] verre sprong : Havok-lichaam van Link is weg");
                    } else if (now - s_Far.m_NoBodySince >= FarNoBodyMs) {
                        Rescue(st, "geen Havok-lichaam");
                    }
                    return true;
                }
            }
            s_Far.m_NoBodySince = 0;
            Place(st, s_Far.m_Target, false);
            const bool steered = s_Far.m_Outside && coop::game::SteerWorldLoader(s_Far.m_Target);
            const bool terrain = !s_Far.m_Outside || coop::game::IsTerrainReady(s_Far.m_Target);
            const std::uint32_t reasons = coop::game::PauseReasons();
            const bool loading = (reasons & coop::game::PauseGroundLoading) != 0;
            if (loading && !s_Far.m_SawLoading) {
                s_Far.m_SawLoading = true;
                Logging.Log("[botw-coop] verre sprong : het spel laadt de grond (na %lu ms), lader %s", now - s_Far.m_Since,
                    steered ? "gestuurd" : "NIET gestuurd");
            }
            if ((reasons & coop::game::PauseMenu) != 0)
                s_Far.m_Since = now;  /* de tijd telt pas na het menu */
            /* Tijdens een filmpje meldt het spel ontbrekende grond niet (main+0xc43cd8) : dan langer wachten, niet eeuwig. */
            if (reasons != 0 || !terrain)
                s_Far.m_ClearSince = 0;
            else if (s_Far.m_ClearSince == 0)
                s_Far.m_ClearSince = now;
            const std::uint64_t held = now - s_Far.m_Since;
            const bool steady = s_Far.m_ClearSince != 0 && now - s_Far.m_ClearSince >= (coop::cutscene::IsEventActive() ? FarEventSteadyMs : FarSteadyMs) && held >= FarMinHoldMs;
            if (held > (s_Far.m_Back ? FarBackTimeoutMs : FarTimeoutMs) && !steady) {
                Logging.Log("[botw-coop] verre sprong : na %lu ms pauzeredenen %x, terrein %s, lader %s", held, reasons,
                    terrain ? "klaar" : "NIET klaar", steered ? "gestuurd" : "NIET gestuurd");
                FarFailed(st, "grond niet geladen");
            } else if (steady) {
                Logging.Log("[botw-coop] verre sprong : losgelaten na %lu ms, laden %s", held, s_Far.m_SawLoading ? "gezien" : "niet gezien");
                s_Far.m_Phase = FarJump::Guard;
                s_Far.m_Since = now;
            }
            return s_Far.m_Phase == FarJump::Hold;
        }

        bool OnFoot(std::uint8_t state) {
            return state == coop::anim_state::Ground || state == coop::anim_state::Guard || state == coop::anim_state::Sneak
                || (state >= coop::anim_state::Push && state <= coop::anim_state::Scope); /* duwen, kou, dragen, mikken, rune... */
        }

        bool Riding(std::uint8_t state) {
            return state == coop::anim_state::Horse || state == coop::anim_state::Bike || state == coop::anim_state::Wheelie;
        }

        /* Laatste plek waar Link zelf op de grond stond : daarheen kan hij terug als hij vallend of klimmend vertrok. */
        float s_Ground[3] = {};
        std::uintptr_t s_GroundActor = 0;

        /* Partner staat (al even) op iets vasts ; een ruiter ook : wij landen naast het paard. */
        bool PartnerOnGround(const coop::session::Sample& prev, const coop::session::Sample& last, bool far) {
            const std::uint8_t state = coop::anim_state::g_Remote.load();
            const std::uint64_t now = coop::clock::NowMs();
            if ((!OnFoot(state) && !Riding(state)) || ((far || state == coop::anim_state::Aim) && std::fabs(last.m_Mtx[7] - prev.m_Mtx[7]) > 0.3f)) {
                s_Req.m_PeerOkSince = 0;
                return false;
            }
            if (s_Req.m_PeerOkSince == 0)
                s_Req.m_PeerOkSince = now;
            return now - s_Req.m_PeerOkSince >= PeerSteadyMs;
        }

        /* "<tekst> <partner> (<afstand> m)" */
        void SayPartner(const char* format, float d) {
            char msg[64];
            std::snprintf(msg, sizeof(msg), format, coop::net_probe::Name(coop::session::g_Remote.Id()).c, static_cast<int>(d));
            coop::notify::Post(msg);
        }

        /* Reis van het verzoek ; mislukt het vragen, dan straks nog eens. */
        bool RequestTravel(int index, const float link[3], const char* why, float d) {
            s_Req.m_Reason = nullptr;
            if (!StartTravel(index, link, why)) {
                RequestFailed("reis niet mogelijk");
                return false;
            }
            s_Req.m_Travels++;
            SayPartner(Tr("Reis naar %s (%d m)", "Traveling to %s (%d m)"), d);
            return true;
        }

        /* Partner in een andere kaart of zonder plek : true als de reis erheen begon of het verzoek wacht. */
        void HandleElsewhere(const coop::game::PlayerState& st) {
            char remoteStage[64], here[64];
            coop::session::Sample far;
            if (coop::session::g_Remote.SnapshotAnyStage(remoteStage, far) && coop::game::ReadStageKey(here)
                && std::strcmp(remoteStage, here) != 0) {
                /* Wij binnen (heiligdom, Goddelijk Beest), de partner buiten : naar het reispunt bij hem. */
                if (std::strcmp(remoteStage, "MainField") == 0 && s_Req.m_Travels < MaxTravels) {
                    const float target[3] = { far.m_Mtx[3], far.m_Mtx[7], far.m_Mtx[11] };
                    float dist = 0.0f;
                    bool known = false;
                    const int i = BestTravelPoint(target, coop::config::g_FarJump ? FarMaxDistance : MaxDistance, dist, known);
                    if (i >= 0) {
                        RequestTravel(i, st.m_Pos, known ? "partner buiten" : "partner buiten, onontdekt punt", dist);
                        return;
                    }
                }
                WaitFor(Tr("partner is op een andere kaart", "partner is on another map"));
                return;
            }
            WaitFor(Tr("partner laadt nog", "partner is loading"));
        }

        /* Partner verder dan MaxDistance : reizen als dat duidelijk scheelt, anders springen. */
        void HandleFar(const coop::game::PlayerState& st, const coop::session::Sample& prev, const coop::session::Sample& last, float d) {
            char stage[64];
            if (!coop::game::ReadStageKey(stage))
                return;
            const bool outside = std::strcmp(stage, "MainField") == 0;
            const bool canJump = coop::config::g_FarJump && outside && d <= FarMaxDistance;
            /* De keuze (met alle vlaggen lezen) niet elk beeld : alleen als er iets kan. */
            static std::uint64_t s_NextChoice = 0;
            static bool s_Jump = false;
            const std::uint64_t now = coop::clock::NowMs();
            if (now >= s_NextChoice || !canJump) {
                s_NextChoice = now + 2000;
                s_Jump = canJump;
                float toPartner = 0.0f;
                bool known = false;
                const int i = outside && s_Req.m_Travels < MaxTravels
                    ? BestTravelPoint(s_Target, coop::config::g_FarJump ? FarMaxDistance : MaxDistance, toPartner, known) : -1;
                const bool closer = i >= 0 && toPartner + 50.0f < d;
                /* Kan de sprong ook : alleen reizen naar een ontdekt punt dat echt scheelt, of als springen al mislukte. */
                const bool travel = closer && (!canJump || (known && (toPartner <= MaxDistance || toPartner < d * 0.5f || s_Req.m_Fails > 0)));
                Logging.Log("[botw-coop] teleportverzoek : partner op %.0f m, punt op %.0f m van hem (%s), sprong %s -> %s",
                    static_cast<double>(d), static_cast<double>(toPartner), known ? "ontdekt" : "onontdekt",
                    canJump ? "kan" : "kan niet", travel ? "reizen" : canJump ? "springen" : "geen weg");
                if (travel) {
                    RequestTravel(i, st.m_Pos, known ? "partner" : "partner, onontdekt punt", d);
                    s_NextChoice = 0;
                    return;
                }
            }
            if (s_Jump) {
                if (!OnFoot(coop::anim_state::Local())) {
                    WaitFor(Tr("ga op vaste grond staan", "stand on solid ground"));
                    return;
                }
                if (!PartnerOnGround(prev, last, true)) {
                    WaitFor(Tr("partner staat niet op de grond", "partner is not on the ground"));
                    return;
                }
                const float exact[3] = { last.m_Mtx[3], last.m_Mtx[7] + 0.5f, last.m_Mtx[11] };
                s_NextChoice = 0;
                s_Req.m_Reason = nullptr;
                if (StartFar(st, s_Target, exact, "partner")) {
                    s_Far.m_Request = true;
                    SayPartner(Tr("Teleport naar %s (%d m)", "Teleporting to %s (%d m)"), d);
                } else {
                    RequestFailed("Havok-lichaam niet gevonden");
                }
                return;
            }
            /* Geen reispunt dichter bij hem : zeg hoe ver en welke kant op (noord = -Z, met de klok mee, zoals onder de minimap). */
            constexpr float DegreesPerRadian = 57.2957795f;
            const float dx = last.m_Mtx[3] - st.m_Pos[0], dz = last.m_Mtx[11] - st.m_Pos[2];
            const int degrees = dx * dx + dz * dz < 1.0f ? -1
                : (static_cast<int>(std::lround(std::atan2(dx, -dz) * DegreesPerRadian)) + 360) % 360;
            char where[24], msg[64];
            coop::partner_ui_text::Distance(static_cast<int>(std::lround(d)), coop::partner_ui_text::DirectionIndex(degrees),
                coop::config::g_English, where, sizeof(where));
            std::snprintf(msg, sizeof(msg), Tr("Partner te ver: %s. Loop of zweef", "Partner too far: %s. Walk or glide"), where);
            DropRequest("partner te ver en geen reispunt dat 50 m dichterbij ligt", msg);
        }

        /* Partner binnen MaxDistance in dezelfde kaart. */
        void HandleNear(const coop::game::PlayerState& st, const coop::session::Sample& prev, const coop::session::Sample& last, float d) {
            if (!PartnerOnGround(prev, last, false)) {
                WaitFor(Tr("partner staat niet op de grond", "partner is not on the ground"));
                return;
            }
            s_Req.m_Reason = nullptr;
            const std::uint8_t local = coop::anim_state::Local();
            const bool ownGround = !OnFoot(local) && s_GroundActor == st.m_PlayerActor && Dist(s_Ground, st.m_Pos) < 100.0f;
            float from[3];
            std::memcpy(from, ownGround ? s_Ground : st.m_Pos, sizeof(from));
            Logging.Log("[botw-coop] teleportatie : van (%.2f, %.2f, %.2f) naar J%d (%.2f, %.2f, %.2f), %.1f m, houding %d",
                static_cast<double>(st.m_Pos[0]), static_cast<double>(st.m_Pos[1]), static_cast<double>(st.m_Pos[2]),
                coop::session::g_Remote.Id(), static_cast<double>(s_Target[0]), static_cast<double>(s_Target[1]), static_cast<double>(s_Target[2]),
                static_cast<double>(d), local);
            /* Alleen met het gecontroleerde lichaam : anders blijft de valsnelheid staan en kan de bewaking niets. */
            int which = -1;
            if (HavokBody(st, which) == 0 || !s_VtableOk || !Place(st, s_Target, true)) {
                /* Dan via een ontdekt reispunt : daarna staat Link op de grond en lukt de rest gewoon. */
                char here[64];
                float toPartner = 0.0f;
                bool known = false;
                const int i = coop::game::ReadStageKey(here) && std::strcmp(here, "MainField") == 0 && s_Req.m_Travels < MaxTravels
                    ? BestTravelPoint(s_Target, MaxDistance, toPartner, known) : -1;
                if (i >= 0 && known) {
                    RequestTravel(i, st.m_Pos, "geen lichaam", d);
                    return;
                }
                RequestFailed("Havok-lichaam niet gevonden");
                return;
            }
            s_HoldLeft = HoldFrames;
            s_HoldTrack = last.m_Track;
            SayPartner(Tr("Geteleporteerd naar %s (%d m)", "Teleported to %s (%d m)"), d);
            char stage[64];
            const float exact[3] = { last.m_Mtx[3], last.m_Mtx[7] + 0.5f, last.m_Mtx[11] };
            GuardShort(st, from, exact, coop::game::ReadStageKey(stage) && std::strcmp(stage, "MainField") == 0);
        }

        /* Elk beeld waarin Link vrij is : het verzoek een stap verder. */
        void FollowRequest(const coop::game::PlayerState& st) {
            const std::uint64_t now = coop::clock::NowMs();
            const int peer = coop::session::g_Remote.Id();
            if ((peer != 0 && peer != s_Req.m_Peer) || coop::net_probe::g_Byes[s_Req.m_Peer & 15].load() != s_Req.m_Byes
                || (peer == 0 && s_Req.m_ForCutscene)) {
                DropRequest("andere partner", Tr("Teleport vervallen: partner is weg", "Teleport cancelled: partner left"));
                return;
            }
            if (peer == 0) {
                if (s_Req.m_PeerGoneSince == 0)
                    s_Req.m_PeerGoneSince = now;
                if (now - s_Req.m_PeerGoneSince > PeerGoneMs)
                    DropRequest("partner weg", Tr("Teleport vervallen: partner is weg", "Teleport cancelled: partner left"));
                else
                    WaitFor(Tr("partner is even weg", "partner is away"));
                return;
            }
            s_Req.m_PeerGoneSince = 0;
            char stage[64];
            if (s_Req.m_Invite[0] != 0 && coop::session::g_Remote.RemoteStage(stage) && std::strcmp(stage, s_Req.m_Invite) != 0) {
                DropRequest("partner is weg van de plek waarvoor hij uitnodigde", Tr("Teleport vervallen: partner is weer buiten", "Teleport cancelled: partner went out"));
                return;
            }
            if (RefuseSwordTrial()) {
                DropRequest("Proef van het Zwaard");
                return;
            }
            if (now > s_Req.m_Until) {
                DropRequest("te lang gewacht", Tr("Teleport vervallen: het duurde te lang", "Teleport cancelled: took too long"));
                return;
            }
            if (now < s_Req.m_NextTry)
                return;
            if (coop::cutscene::IsEventActive()) {
                WaitFor(Tr("gesprek of filmpje bezig", "talk or cutscene busy"));
                return;
            }
            if (Riding(coop::anim_state::Local())) {
                WaitFor(Tr("stap eerst af", "dismount first"));
                return;
            }
            if ((coop::game::PauseReasons() & coop::game::PauseMenu) != 0)
                return;
            if (const Beast* b = PartnerBeastElsewhere()) {
                if (s_Req.m_Travels >= MaxTravels || !coop::game::ChangeStage(b->m_Map, b->m_Entry)) {
                    RequestFailed("ingang van het heiligdom of Goddelijk Beest geweigerd");
                    return;
                }
                TravelStarted(-1);
                s_Req.m_Travels++;
                s_Req.m_Reason = nullptr;
                Logging.Log("[botw-coop] reis : mee met de partner naar %s %s", b->m_Map, b->m_Entry);
                char msg[64];
                std::snprintf(msg, sizeof(msg), Tr("Mee naar %s", "Heading to %s"), b->m_Name);
                coop::notify::Post(msg);
                return;
            }
            coop::session::Sample prev, last;
            std::uint64_t updates = 0;
            if (!coop::session::g_Remote.Snapshot(prev, last, updates)) {
                HandleElsewhere(st);
                return;
            }
            s_Target[0] = last.m_Mtx[3];
            s_Target[1] = last.m_Mtx[7] + 1.0f;  /* achter hem kan de helling hoger liggen */
            s_Target[2] = last.m_Mtx[11];
            /* 1,2 m achter de partner (tegen zijn kijkrichting in : daar kwam hij meestal vandaan, dus begaanbaar). Precies
               op hem verborg remote_actor de pop tot jullie uit elkaar liepen (melding 21-12-2026 : "rendert niet gelijk"). */
            if (const float fx = last.m_Mtx[2], fz = last.m_Mtx[10], fl = std::sqrt(fx * fx + fz * fz); fl > 0.5f) {
                s_Target[0] -= fx / fl * BehindPartnerM;
                s_Target[2] -= fz / fl * BehindPartnerM;
            }
            const float d = Dist(s_Target, st.m_Pos);
            if (d > MaxDistance)
                HandleFar(st, prev, last, d);
            else
                HandleNear(st, prev, last, d);
        }

    }

    namespace {
        struct Return {
            bool m_Active = false;
            float m_Pos[3] = {};
            std::uint64_t m_Since = 0;
            std::uint64_t m_NextTry = 0;
            std::uint32_t m_SaveLoads = 0;
            int m_Travels = 0, m_Jumps = 0;
        };
        Return s_Return;
        constexpr std::uint64_t ReturnLimitMs = 180000, ReturnRetryMs = 1000;
        constexpr float ReturnedM = 5.0f;

        void EndReturn(const char* why, bool arrived) {
            Logging.Log("[botw-coop] terug na filmpje : %s (%lu ms, %d reizen, %d sprongen)", why, coop::clock::NowMs() - s_Return.m_Since,
                s_Return.m_Travels, s_Return.m_Jumps);
            s_Return = {};
            if (!arrived)
                coop::notify::Post(Tr("Terug naar je oude plek lukte niet", "Could not return to your old place"));
        }

        /* Zelfde wegen als naar de partner : kort zetten, ver springen, of eerst reizen. */
        void FollowReturn(const coop::game::PlayerState& st) {
            const std::uint64_t now = coop::clock::NowMs();
            if (coop::saves::ReadEvents().m_Loaded != s_Return.m_SaveLoads || coop::status::g_LocalLife.load() == 0) {
                s_Return = {};
                return;
            }
            if (now - s_Return.m_Since > ReturnLimitMs) {
                EndReturn("te lang geduurd", false);
                return;
            }
            if (now < s_Return.m_NextTry)
                return;
            s_Return.m_NextTry = now + ReturnRetryMs;
            char stage[64];
            if (coop::cutscene::IsEventActive() || (coop::game::PauseReasons() & coop::game::PauseMenu) != 0
                || !coop::game::ReadStageKey(stage) || !OnFoot(coop::anim_state::Local()))
                return;
            const float d = Dist(s_Return.m_Pos, st.m_Pos);
            const bool outside = std::strcmp(stage, "MainField") == 0;
            if (outside && d <= ReturnedM) {
                EndReturn("weer op de oude plek", true);
                return;
            }
            if (outside && d <= MaxDistance) {
                if (s_Return.m_Jumps++ < 3 && PlaceAt(s_Return.m_Pos[0], s_Return.m_Pos[1] + 0.5f, s_Return.m_Pos[2], "terug na filmpje")) {
                    GuardShort(st, st.m_Pos, s_Return.m_Pos, true);
                    s_Far.m_Request = false; /* geen verzoek naar de partner */
                } else if (s_Return.m_Jumps > 3)
                    EndReturn("korte sprong mislukt", false);
                return;
            }
            if (outside && coop::config::g_FarJump && d <= FarMaxDistance && s_Return.m_Jumps < 3) {
                s_Return.m_Jumps++;
                const float target[3] = { s_Return.m_Pos[0], s_Return.m_Pos[1] + 0.5f, s_Return.m_Pos[2] };
                StartFar(st, target, target, "terug na filmpje");
                return;
            }
            float dist = 0.0f;
            bool known = false;
            const int i = s_Return.m_Travels < 2
                ? BestTravelPoint(s_Return.m_Pos, coop::config::g_FarJump ? FarMaxDistance : MaxDistance, dist, known) : -1;
            if (i < 0 || (outside && dist + 50.0f >= d)) {
                EndReturn("geen weg terug", false);
                return;
            }
            if (StartTravel(i, st.m_Pos, "terug na filmpje"))
                s_Return.m_Travels++;
        }
    }

    void RequestReturn(const float pos[3]) {
        if (s_Req.m_Active)
            return; /* de speler wil zelf ergens heen */
        s_Return = {};
        s_Return.m_Active = true;
        std::memcpy(s_Return.m_Pos, pos, sizeof(s_Return.m_Pos));
        s_Return.m_Since = coop::clock::NowMs();
        s_Return.m_SaveLoads = coop::saves::ReadEvents().m_Loaded;
        Logging.Log("[botw-coop] terug na filmpje : naar (%.1f, %.1f, %.1f)", static_cast<double>(pos[0]), static_cast<double>(pos[1]),
            static_cast<double>(pos[2]));
    }

    std::uint64_t FilterPad(std::uint64_t buttons) {
        constexpr std::uint64_t ReplayMs = 120;    /* duree de l'appui rendu */
        static std::uint64_t s_ReplayUntil = 0;
        static coop::HoldButton s_Stick;
        const std::uint64_t now = coop::clock::NowMs();
        const auto event = s_Stick.Feed((buttons & ButtonStickL) != 0, now);
        coop::tpa::NoteHold(coop::tpa::Left, event, s_Stick);
        if (event == coop::HoldButton::Event::Released && !s_Stick.Fired())
            s_ReplayUntil = now + ReplayMs; /* losgelaten voor de 1,5 s : een gewone klik, terug naar het spel */
        if (event == coop::HoldButton::Event::Fired) {
            /* tpa.hpp : met toestemming wordt het eerst een vraag aan de partner (behalve bij een uitnodiging naar een
               Divine Beast), en een open vraag van de partner wordt hiermee beantwoord. In de Proef van het Zwaard
               vragen we niets en zeggen we geen ja : de vraag van de partner verloopt dan of krijgt een nee. */
            if (coop::transfers::AnswerHeld(true)) {
                /* Ja op een aangeboden voorwerp (transfers.cpp). */
            } else if (s_Req.m_Active && !coop::tpa::HasIncoming()) {
                /* Nog eens lang drukken : het wachtende verzoek stoppen. Een sprong of reis die al loopt maakt zichzelf af. */
                if (s_Travelling || s_Far.m_Phase != FarJump::None)
                    coop::notify::Post(Tr("Teleport is al bezig", "Teleport already in progress"));
                else
                    DropRequest("gestopt door de speler", Tr("Teleport gestopt", "Teleport cancelled"));
            } else if (!RefuseSwordTrial()) {
                const bool asked = coop::tpa::HasIncoming();
                const Beast* invite = coop::config::g_BeastInvite ? PartnerBeastElsewhere() : nullptr;
                if (!coop::tpa::OnHoldLeft(invite != nullptr)) {
                    RequestJoinPartner();
                    if (invite != nullptr && !asked && coop::config::g_TpConsent)
                        std::snprintf(s_Req.m_Invite, sizeof(s_Req.m_Invite), "%s", invite->m_Map);
                }
            }
        }
        return !s_Stick.Active() && now < s_ReplayUntil ? buttons | ButtonStickL : buttons & ~ButtonStickL;
    }

    /* Fil du jeu : annonce une fois que le partenaire est entre dans une Creature divine. */
    void AnnounceBeast() {
        static std::uint64_t s_NextCheck = 0;
        static char s_Announced[32] = {};
        static std::uint64_t s_LastSeen = 0;
        const std::uint64_t now = coop::clock::NowMs();
        if (now < s_NextCheck)
            return;
        s_NextCheck = now + 1000;
        const Beast* b = coop::config::g_BeastInvite ? PartnerBeastElsewhere() : nullptr;
        if (b == nullptr) {
            /* Geen positie (menu, laadscherm, haperende verbinding) : pas na 30 s opnieuw aankondigen. */
            if (s_Announced[0] != 0 && now - s_LastSeen > 30000)
                s_Announced[0] = 0;
            return;
        }
        s_LastSeen = now;
        if (std::strcmp(b->m_Map, s_Announced) == 0)
            return;
        std::snprintf(s_Announced, sizeof(s_Announced), "%s", b->m_Map);
        char msg[96];
        if (b == &s_Shrine)
            std::snprintf(msg, sizeof(msg), Tr("%s doet %s", "%s is doing %s"), coop::net_probe::Name(coop::session::g_Remote.Id()).c, b->m_Name);
        else
            std::snprintf(msg, sizeof(msg), Tr("%s is in %s", "%s is in %s"), coop::net_probe::Name(coop::session::g_Remote.Id()).c, b->m_Name);
        coop::notify::Post(msg);
        coop::notify::Post(Tr("Mee? Houd linker stick ingedrukt", "Join? Hold the left stick"));
        Logging.Log("[botw-coop] partner in %s : uitnodiging getoond", b->m_Map);
    }

    void RequestJoinPartner(std::uint64_t limitMs) {
        const int peer = coop::session::g_Remote.Id();
        if (peer == 0) {
            coop::notify::Post(Tr("Teleport: geen partner online", "Teleport: no partner online"), coop::notify::TagNoPartner);
            return;
        }
        const std::uint64_t now = coop::clock::NowMs();
        s_Return = {};
        if (!s_Req.m_Active || s_Req.m_Peer != peer) {
            s_Req = {};
            s_Req.m_Active = true;
            s_Req.m_Peer = peer;
            s_Req.m_Since = now;
            s_Req.m_Byes = coop::net_probe::g_Byes[peer & 15].load();
            s_Req.m_SaveLoads = coop::saves::ReadEvents().m_Loaded;
            s_Req.m_ForCutscene = limitMs < JoinLimitMs;
            /* Een sprong die nog loopt was voor een ander verzoek. */
            s_Far.m_Request = false;
        } else if (limitMs >= JoinLimitMs) {
            s_Req.m_ForCutscene = false;    /* nu is er wel een ja */
            s_Req.m_Invite[0] = 0;
        }
        if (s_Req.m_Until < now + limitMs)
            s_Req.m_Until = now + limitMs;
        Logging.Log("[botw-coop] teleportverzoek : naar J%d, hooguit %lu ms", peer, limitMs);
    }

    bool IsMovingLink() {
        return s_Travelling || s_HoldLeft > 0 || s_Far.m_Phase == FarJump::Hold;
    }

    bool IsBusy() {
        return s_Req.m_Active || s_Return.m_Active || s_Travelling || s_HoldLeft > 0 || s_Far.m_Phase == FarJump::Hold;
    }

    void OnFrame() {
        coop::game::PlayerState st;
        const bool ready = coop::game::ReadPlayer(st) && st.m_PlayerActor != 0 && coop::game::IsWorldReady();
        /* Dood of een andere save geladen : het verzoek geldt niet meer. */
        if (s_Req.m_Active && (coop::status::g_LocalLife.load() == 0 || coop::saves::ReadEvents().m_Loaded != s_Req.m_SaveLoads))
            DropRequest("dood of een save geladen", Tr("Teleport vervallen: vraag het opnieuw", "Teleport cancelled: ask again"));
        if (FollowTravel(ready, st) || FollowFar(ready, st))
            return;
        if (!ready) {
            s_HoldLeft = 0;
            return;
        }
#ifdef COOP_REMOTE_PAD
        if (s_DebugTravelRequested) {
            /* Essai : voyage vers le point le plus proche de Link a plus de 300 m (COOP_TEST_TRAVEL_MIN pour changer). */
#ifndef COOP_TEST_TRAVEL_MIN
#define COOP_TEST_TRAVEL_MIN 300
#endif
            s_DebugTravelRequested = false;
            float d = 0.0f;
            const int i = NearestTravelPoint(st.m_Pos, st.m_Pos, static_cast<float>(COOP_TEST_TRAVEL_MIN), d);
            if (i >= 0)
                StartTravel(i, st.m_Pos, "essai");
            else
                Logging.Log("[botw-coop] reis (test) : geen reispunt op meer dan 300 m (%d punten gelezen)",
                    coop::config::g_TravelPointCount.load());
            return;
        }
#endif
        if (s_HoldLeft > 0) {
            if (s_HoldTrack != 0) {
                coop::session::Sample prev, last;
                std::uint64_t updates = 0;
                if (!coop::session::g_Remote.Snapshot(prev, last, updates) || last.m_Track != s_HoldTrack) {
                    s_HoldLeft = 0;
                    return;
                }
            }
            s_HoldLeft--;
            Place(st, s_Target, false);
            if (s_HoldLeft == 0)
                Logging.Log("[botw-coop] teleportatie : aankomst, positie (%.2f, %.2f, %.2f)",
                    static_cast<double>(st.m_Pos[0]), static_cast<double>(st.m_Pos[1]), static_cast<double>(st.m_Pos[2]));
            return;
        }
        AnnounceBeast();
        if (s_Travelling || s_Far.m_Phase != FarJump::None)
            return;
        if (OnFoot(coop::anim_state::Local())) {
            std::memcpy(s_Ground, st.m_Pos, sizeof(s_Ground));
            s_GroundActor = st.m_PlayerActor;
        }
        if (s_Req.m_Active)
            FollowRequest(st);
        else if (s_Return.m_Active)
            FollowReturn(st);
    }

    bool PlaceAt(float x, float y, float z, const char* why) {
        coop::game::PlayerState st;
        if (!coop::game::ReadPlayer(st) || st.m_PlayerActor == 0 || !coop::game::IsWorldReady() || s_Travelling
            || s_Far.m_Phase == FarJump::Hold)
            return false;
        const float target[3] = { x, y, z };
        const float d = Dist(target, st.m_Pos);
        if (d > MaxDistance)
            return false;
        std::memcpy(s_Target, target, sizeof(target));
        if (!Place(st, s_Target, true))
            return false;
        if (s_Far.m_Phase != FarJump::None)
            FarEnd(true, why);
        s_HoldTrack = 0;
        s_HoldLeft = HoldFrames;
        Logging.Log("[botw-coop] teleportatie (%s) : van (%.2f, %.2f, %.2f) naar (%.2f, %.2f, %.2f), %.1f m", why,
            static_cast<double>(st.m_Pos[0]), static_cast<double>(st.m_Pos[1]), static_cast<double>(st.m_Pos[2]),
            static_cast<double>(x), static_cast<double>(y), static_cast<double>(z), static_cast<double>(d));
        return true;
    }

#ifdef COOP_REMOTE_PAD
    void DebugTravel() {
        s_DebugTravelRequested = true;
    }

    void DebugTravelNear(float x, float z) {
        coop::game::PlayerState st;
        if (!coop::game::ReadPlayer(st) || st.m_PlayerActor == 0 || !coop::game::IsWorldReady() || s_Travelling)
            return;
        /* Essai : x = 9000 + n entre dans la Creature divine n (0 Medoh, 1 Ruta, 2 Rudania, 3 Naboris).
           Carte et point d'apres un evenement du jeu (ChangeScene "MainFieldDungeon/RemainsFire",
           "Entrance_1") et Map/MainFieldDungeon/Static.smubin (Bootup.pack) : Entrance_1 pour les quatre. */
        if (x >= 9000.0f && x < 9004.0f) {
            static const char* const Beasts[] = { "MainFieldDungeon/RemainsWind", "MainFieldDungeon/RemainsWater",
                "MainFieldDungeon/RemainsFire", "MainFieldDungeon/RemainsElectric" };
            const char* map = Beasts[static_cast<int>(x - 9000.0f)];
            /* z = 1 : point StartDemoEnter (meme fichier Static.smubin, present pour Wind, Water, Fire et
               Electric), essai rn3 : Vah Naboris reste en chargement avec Entrance_1 (rn1, rn2). */
            const char* pos = z > 0.5f ? "StartDemoEnter" : "Entrance_1";
            const bool ok = coop::game::ChangeStage(map, pos);
            Logging.Log("[botw-coop] reis (test) : naar %s %s -> %s", map, pos, ok ? "gevraagd" : "GEWEIGERD");
            return;
        }
        /* Essai : x = 9100 + n entre dans le sanctuaire n ("CDungeon/DungeonNNN", "Entrance_1" : point
           liste pour les 120 sanctuaires dans Map/CDungeon/Static.smubin, Bootup.pack ; forme de la carte
           supposee comme "MainFieldDungeon/RemainsFire"). */
        if (x >= 9100.0f && x < 9300.0f) {
            char map[32];
            std::snprintf(map, sizeof(map), "CDungeon/Dungeon%03d", static_cast<int>(x - 9100.0f));
            const bool ok = coop::game::ChangeStage(map, "Entrance_1");
            Logging.Log("[botw-coop] reis (test) : naar %s Entrance_1 -> %s", map, ok ? "gevraagd" : "GEWEIGERD");
            return;
        }
        /* Essai : x = 9300 + n entre dans l'Epreuve de l'epee (DLC 1). Cartes et points d'apres les
           ChangeScene de l'evenement EventFlow/100enemy.bfevfl (Event/100enemy.sbeventpack, jeu de base) :
           0 AocField/A-1 Air_2, 1 AocField/A-1 Entrance_1, 2 AocField/B-2 Night_1. */
        if (x >= 9300.0f && x < 9303.0f) {
            static const char* const Maps[] = { "AocField/A-1", "AocField/A-1", "AocField/B-2" };
            static const char* const Points[] = { "Air_2", "Entrance_1", "Night_1" };
            const int n = static_cast<int>(x - 9300.0f);
            const bool ok = coop::game::ChangeStage(Maps[n], Points[n]);
            Logging.Log("[botw-coop] reis (test) : naar %s %s -> %s", Maps[n], Points[n], ok ? "gevraagd" : "GEWEIGERD");
            return;
        }
        const float target[3] = { x, st.m_Pos[1], z };
        float d = 0.0f;
        const int i = NearestTravelPoint(target, st.m_Pos, 0.0f, d);
        Logging.Log("[botw-coop] reis (test) : naar (%.0f, %.0f), punt %d op %.0f m van het doel", static_cast<double>(x),
            static_cast<double>(z), i, static_cast<double>(d));
        if (i >= 0)
            StartTravel(i, st.m_Pos, "essai cible");
    }

    void DebugPlaceAt(float x, float y, float z) {
        coop::game::PlayerState st;
        if (!coop::game::ReadPlayer(st) || st.m_PlayerActor == 0 || !coop::game::IsWorldReady())
            return;
        const float target[3] = { x, y, z };
        const float d = Dist(target, st.m_Pos);
        if (d > MaxDistance) {
            Logging.Log("[botw-coop] test plaatsing : (%.0f, %.0f, %.0f) op %.0f m, te ver", static_cast<double>(x),
                static_cast<double>(y), static_cast<double>(z), static_cast<double>(d));
            return;
        }
        std::memcpy(s_Target, target, sizeof(target));
        if (!Place(st, s_Target, true))
            return;
        s_HoldTrack = 0;
        s_HoldLeft = HoldFrames;
        Logging.Log("[botw-coop] test plaatsing : Link neergezet op (%.1f, %.1f, %.1f), %.0f m", static_cast<double>(x),
            static_cast<double>(y), static_cast<double>(z), static_cast<double>(d));
    }

    void DebugFarJump(float x, float y, float z) {
        constexpr float Limit = 1200.0f;
        coop::game::PlayerState st;
        char stage[64];
        if (!coop::game::ReadPlayer(st) || st.m_PlayerActor == 0 || !coop::game::IsWorldReady() || s_Travelling
            || s_Far.m_Phase == FarJump::Hold || !coop::game::ReadStageKey(stage) || std::strcmp(stage, "MainField") != 0) {
            Logging.Log("[botw-coop] verre sprong (meetsprong) : nu niet (laden, reis, vorige sprong of niet buiten)");
            return;
        }
        const float target[3] = { x, y, z };
        if (Dist(target, st.m_Pos) > Limit || !StartFar(st, target, target, "meetsprong"))
            Logging.Log("[botw-coop] verre sprong (meetsprong) : niet gedaan, %.0f m", static_cast<double>(Dist(target, st.m_Pos)));
    }

    void DebugLift(float height) {
        coop::game::PlayerState st;
        if (!coop::game::ReadPlayer(st) || st.m_PlayerActor == 0 || !coop::game::IsWorldReady())
            return;
        s_Target[0] = st.m_Pos[0];
        s_Target[1] = st.m_Pos[1] + height;
        s_Target[2] = st.m_Pos[2];
        if (!Place(st, s_Target, true))
            return;
        s_HoldTrack = 0;
        s_HoldLeft = 2; /* tenu 2 images, puis Link tombe de la hauteur de depart posee par Place */
        Logging.Log("[botw-coop] test val van de speler : Link %.0f m opgetild op (%.2f, %.2f, %.2f)", static_cast<double>(height),
            static_cast<double>(s_Target[0]), static_cast<double>(s_Target[1]), static_cast<double>(s_Target[2]));
    }

    void DebugGoToFirstChest() {
        /* Position mesuree pour ouvrir le premier coffre de la sauvegarde de test (NOTES 5.8), face au sud. */
        coop::game::PlayerState st;
        if (!coop::game::ReadPlayer(st) || st.m_PlayerActor == 0 || !coop::game::IsWorldReady())
            return;
        s_Target[0] = -1112.08f;
        s_Target[1] = 237.9f;
        s_Target[2] = 1893.10f;
        if (!Place(st, s_Target, true))
            return;
        s_HoldTrack = 0;
        s_HoldLeft = 2;
        Logging.Log("[botw-coop] test kist : Link neergezet voor de eerste kist (%.2f, %.2f, %.2f)",
            static_cast<double>(s_Target[0]), static_cast<double>(s_Target[1]), static_cast<double>(s_Target[2]));
    }

    void DebugGoToNearestChest(float side) {
        /* Essai coffre sans ecran : Link pose a 1,6 m du coffre (TBox_*) le plus proche (300 m), le long de l'axe
           avant (+Z, side > 0) ou arriere (-Z) de sa matrice, a la hauteur du coffre + 0,3 m. L'axe avant du coffre
           n'est pas mesure : essayer les deux cotes ; drive.py goto vers le coffre pour que Link lui fasse face. */
        coop::game::PlayerState st;
        if (!coop::game::ReadPlayer(st) || st.m_PlayerActor == 0 || !coop::game::IsWorldReady())
            return;
        const auto chest = coop::game::FindActorByPrefix("TBox_", st.m_Pos, 300.0f);
        if (chest == 0) {
            Logging.Log("[botw-coop] test kist : geen kist (TBox_*) binnen 300 m");
            return;
        }
        float m[12];
        coop::game::GetActorMtx(chest, m);
        const float s = side < 0.0f ? -1.0f : 1.0f;
        float fx = m[2] * s, fz = m[10] * s;
        const float len = std::sqrt(fx * fx + fz * fz);
        if (len < 0.01f) {
            fx = 0.0f;
            fz = s;
        } else {
            fx /= len;
            fz /= len;
        }
        s_Target[0] = m[3] + fx * 1.6f;
        s_Target[1] = m[7] + 0.3f;
        s_Target[2] = m[11] + fz * 1.6f;
        if (!Place(st, s_Target, true))
            return;
        s_HoldTrack = 0;
        s_HoldLeft = 2;
        Logging.Log("[botw-coop] test kist : Link neergezet op 1,6 m van kist %s (%.2f, %.2f, %.2f), kant %s, op (%.2f, %.2f, %.2f)",
            coop::game::GetActorName(chest), static_cast<double>(m[3]), static_cast<double>(m[7]), static_cast<double>(m[11]),
            s > 0 ? "+Z" : "-Z", static_cast<double>(s_Target[0]), static_cast<double>(s_Target[1]), static_cast<double>(s_Target[2]));
    }

    void DebugApproachEnemy(float distance) {
        coop::game::PlayerState st;
        float e[3];
        if (!coop::game::ReadPlayer(st) || st.m_PlayerActor == 0 || !coop::game::IsWorldReady()
            || !coop::game::NearestBokoblinPos(e)) {
            Logging.Log("[botw-coop] test benadering : geen actieve Bokoblin in de lijst");
            return;
        }
        /* De l'ennemi vers le joueur, a plat ; Link pose a `distance` m de l'ennemi, 1 m au-dessus. */
        float dx = st.m_Pos[0] - e[0], dz = st.m_Pos[2] - e[2];
        const float len = std::sqrt(dx * dx + dz * dz);
        if (len < 0.01f) {
            dx = 1.0f;
            dz = 0.0f;
        } else {
            dx /= len;
            dz /= len;
        }
        s_Target[0] = e[0] + dx * distance;
        s_Target[1] = e[1] + 1.0f;
        s_Target[2] = e[2] + dz * distance;
        if (!Place(st, s_Target, true))
            return;
        s_HoldTrack = 0;
        s_HoldLeft = 2;
        Logging.Log("[botw-coop] test benadering : Bokoblin op (%.2f, %.2f, %.2f), Link neergezet op (%.2f, %.2f, %.2f)",
            static_cast<double>(e[0]), static_cast<double>(e[1]), static_cast<double>(e[2]),
            static_cast<double>(s_Target[0]), static_cast<double>(s_Target[1]), static_cast<double>(s_Target[2]));
    }
#endif

}
