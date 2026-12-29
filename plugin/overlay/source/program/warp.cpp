#include "warp.hpp"
#include "mouse_input.hpp"
#include "tpa.hpp"
#include "transfers.hpp"
#include "warp_rules.hpp"

#include "anim_state.hpp"
#include "clock.hpp"
#include "config.hpp"
#include "cutscene.hpp"
#include "flags.hpp"
#include "game.hpp"
#include "hold_button.hpp"
#include "notify.hpp"
#include "players.hpp"
#include "partner_ui_text.hpp"
#include "player_damage.hpp"
#include "saves.hpp"
#include "session.hpp"
#include "status.hpp"
#include "switch_ai.hpp"
#include "test_switch.hpp"
#include "warp_look.hpp"

#include "lib.hpp"
#include <lib/log/logger_mgr.hpp>
#include <lib/util/sys/modules.hpp>

#include <atomic>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <initializer_list>
#include "key_tips.hpp"
#include "minigame.hpp"
#include "minigame_ramp.hpp"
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
        constexpr std::uint64_t RetryMs = 3000;
        constexpr std::uint64_t MateWaitMs = 30000;     /* zo lang wachten tot de server hem onze maat maakt */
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
            std::uint64_t m_MateAt = 0;         /* laatst dat hij onze maat was */
            std::uint64_t m_RideSince = 0;      /* wij rijden nog : zo lang drukken wij al op afstappen */
            int m_Fails = 0;
            int m_Travels = 0;
            bool m_JumpSaid = false;            /* "Teleport naar ..." is getoond */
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

        /* Waar wij het lichaam zelf het laatst neerzetten. Zolang het spel laadt loopt Links acteur daar niet achteraan : dan staat het lichaam
           er al en de acteur nog op de oude plek (26-12-2026, 43 m ertussen), en dan is het toch het goede. */
        float s_Put[3] = {};
        bool s_HasPut = false;
        std::uint64_t s_PutMs = 0;                     /* wanneer dat was */
        std::uintptr_t s_Body = 0;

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
                /* Hetzelfde lichaam als waar we net nog in schreven blijft het zijne, ook als het intussen weggleed. (26-12-2026 : bij het surfen liep
                   Link er 40 m bij vandaan, 3 s lang weigerden we het, en hij viel door tot de grond.) */
                const bool ours = i == 0 && vtOk && s_HasPut
                    && (Dist(pos, s_Put) <= 3.0f || (candidates[i] == s_Body && coop::clock::NowMs() - s_PutMs < 5000));
                if (readable && (upright || ours || Dist(pos, st.m_Pos) <= 1.0f)) {
                    which = i;
                    s_VtableOk = vtOk;
                    return candidates[i];
                }
            }
            return 0;
        }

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
        constexpr float ThereM = 6.0f;                  /* zo dichtbij na een directe reis : hij is er al */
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
            bool m_Chased = false;              /* al eens achter een zwevende partner aan gezet */
            warp_rules::Landing m_How = warp_rules::Landing::Ground; /* Aloft : na het loslaten helpt FollowAir */
            bool m_There = false;       /* (Aloft) Link is echt op die plek gezien */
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
        constexpr std::uint64_t TravelNoLoadMs = 15000;   /* pas de chargement vu : le jeu a ignore la demande */
        constexpr std::uint64_t LookWaitMs = 3000;        /* zo lang mag Link opgelost blijven zonder laadscherm */
        constexpr std::uint64_t TravelGroundMs = 15000;   /* na een reis hooguit zo lang wachten op de grond */
        constexpr std::uint64_t ArrivalMs = 60000;        /* zo lang na een reis kan het spel Link nog terugzetten (laadscherm) */
        constexpr std::uint64_t TravelSettleMs = 1500;    /* zo lang na het laden pas verder : kort, het reispunt is alleen een tussenstop */
        constexpr std::uint64_t TravelSafeMs = 4000;
        bool s_Travelling = false;
        void ForgetFall(const coop::game::PlayerState& st);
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

        /* Scene van een speler, ook van wie niet onze maat is. */
        bool StageOf(int id, char (&stage)[64]) {
            if (id == coop::session::g_Remote.Id())
                return coop::session::g_Remote.RemoteStage(stage);
            coop::players::Spot spot;
            for (int i = 0; id > 0 && i < coop::players::Max; i++)
                if (coop::players::g_Table.SpotAt(i, nullptr, coop::clock::NowMs(), spot) && spot.m_Id == id) {
                    std::memcpy(stage, spot.m_Stage, sizeof(stage));
                    return true;
                }
            return false;
        }

        /* Goddelijk Beest of heiligdom waar deze speler is en wij niet (anders nullptr). */
        const Beast* BeastElsewhere(int id) {
            char remote[64];
            if (!StageOf(id, remote))
                return nullptr;
            const Beast* b = FindBeast(remote);
            if (b == nullptr)
                return nullptr;
            char local[64];
            if (coop::game::ReadStageKey(local) && std::strcmp(local, remote) == 0)
                return nullptr;
            return b;
        }

        const Beast* PartnerBeastElsewhere() { return BeastElsewhere(coop::session::g_Remote.Id()); }

        /* Proef van het Zwaard ("AocField/A-1"...) : wij of de partner erin, dan geen teleport (met melding). */
        bool RefuseSwordTrial(bool partnerToo = true) {
            constexpr const char Prefix[] = "AocField/";
            constexpr std::size_t PrefixLen = sizeof(Prefix) - 1;
            char stage[64];
            if (coop::game::ReadStageKey(stage) && std::strncmp(stage, Prefix, PrefixLen) == 0) {
                coop::notify::Post(Tr("Teleport kan niet in de Proef van het Zwaard", "No teleport in the Trial of the Sword"));
                return true;
            }
            if (partnerToo && coop::session::g_Remote.RemoteStage(stage) && std::strncmp(stage, Prefix, PrefixLen) == 0) {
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

        /*
         * Direct bij de partner laden (melding 25-12-2026 : "je komt eerst bij een heiligdom uit, dat wordt ontdekt, en dan pas
         * bij hem"). Het spel zoekt de plek bij een StartPos-naam op in main+0xcf5dac (manager, naam, uit : plek en draaiing,
         * kaart, uit : kaartnaam). Voor de ene naam waar wij om vroegen krijgt het de plek van de partner terug.
         */
        struct Aim {
            char m_Name[48] = {};
            float m_Spot[6] = {};               /* plek, daarna draaiing (rad) */
            std::atomic<bool> m_On { false };
            std::atomic<int> m_Used { 0 };
        };
        Aim s_Aim;

        struct GameString { std::uintptr_t m_Vtable; const char* m_Str; };
        HOOK_DEFINE_TRAMPOLINE(StartPosHook) {
            static bool Callback(std::uintptr_t mgr, const GameString* name, float* out, const GameString* map, void* outMap) {
                const bool found = Orig(mgr, name, out, map, outMap);
                if (!s_Aim.m_On.load(std::memory_order_acquire) || name == nullptr || name->m_Str == nullptr || out == nullptr
                    || std::strcmp(name->m_Str, s_Aim.m_Name) != 0)
                    return found;
                if (s_Aim.m_Used.fetch_add(1, std::memory_order_relaxed) < 8)
                    Logging.Log("[botw-coop] reis : %s (gevonden %d, %.1f %.1f %.1f) wordt de plek van de partner", s_Aim.m_Name, found,
                        static_cast<double>(found ? out[0] : 0.0f), static_cast<double>(found ? out[1] : 0.0f), static_cast<double>(found ? out[2] : 0.0f));
                std::memcpy(out, s_Aim.m_Spot, sizeof(s_Aim.m_Spot));
                return true;
            }
        };

        bool StartTravel(int index, const float link[3], const char* why, const float* spot = nullptr, float yaw = 0.0f) {
            const auto* t = coop::config::GetTravelPoint(index);
            s_Aim.m_On.store(false, std::memory_order_release);
            s_Aim.m_Used.store(0, std::memory_order_relaxed);
            if (t != nullptr && spot != nullptr) {
                std::snprintf(s_Aim.m_Name, sizeof(s_Aim.m_Name), "%s", t->m_StartPos);
                std::memcpy(s_Aim.m_Spot, spot, 12);
                s_Aim.m_Spot[3] = s_Aim.m_Spot[5] = 0.0f;
                s_Aim.m_Spot[4] = yaw;
                s_Aim.m_On.store(true, std::memory_order_release);
            }
            if (t == nullptr || !coop::game::ChangeStage(t->m_Map, t->m_StartPos)) {
                s_Aim.m_On.store(false, std::memory_order_release);
                Logging.Log("[botw-coop] reis : verzoek onmogelijk (punt %d)", index);
                return false;
            }
            TravelStarted(index);
            if (spot != nullptr)
                Logging.Log("[botw-coop] reis : direct naar (%.1f, %.1f, %.1f)", static_cast<double>(spot[0]), static_cast<double>(spot[1]),
                    static_cast<double>(spot[2]));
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
                    s_Aim.m_On.store(false, std::memory_order_release);
                    RequestFailed("het spel weigerde de reis");
                }
                return false;
            }
            /* Hij kan in de lucht aankomen (de partner zweefde) : dat vallen telt niet mee. */
            ForgetFall(st);
            coop::player_damage::g_SafeUntilMs.store(now + TravelSafeMs, std::memory_order_relaxed);
            if (s_TravelReadySince == 0) {
                s_TravelReadySince = now;
                if (s_Aim.m_On.exchange(false, std::memory_order_acq_rel))
                    Logging.Log("[botw-coop] reis : direct, %d keer gebruikt, Link op %.1f m van die plek", s_Aim.m_Used.load(),
                        static_cast<double>(Dist(st.m_Pos, s_Aim.m_Spot)));
                const auto* t = coop::config::GetTravelPoint(s_TravelIndex);
                Logging.Log("[botw-coop] reis : aangekomen op (%.1f, %.1f, %.1f), op %.1f m van het doelpunt, %lu ms na het verzoek",
                    static_cast<double>(st.m_Pos[0]), static_cast<double>(st.m_Pos[1]), static_cast<double>(st.m_Pos[2]),
                    static_cast<double>(t != nullptr ? Dist(st.m_Pos, t->m_Pos) : -1.0f), now - s_TravelSince);
                return true;
            }
            if (now - s_TravelReadySince < TravelSettleMs)
                return true;
            /* Zijn acteur is er al, maar het laadscherm staat er nog tot de grond om hem heen klaar is : zolang afwachten. */
            if ((coop::game::PauseReasons() != 0 || !coop::game::IsTerrainReady(st.m_Pos)) && now - s_TravelReadySince < TravelGroundMs)
                return true;
            Logging.Log("[botw-coop] reis : verder na %lu ms, pauzeredenen %x", now - s_TravelReadySince, coop::game::PauseReasons());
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
            std::memcpy(s_Put, target, sizeof(s_Put));
            s_HasPut = true;
            s_PutMs = coop::clock::NowMs();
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

        /* Link staat niet waar wij hem elk beeld neerzetten : vlak na een reis is het lichaam dat wij vonden soms al vervangen
           (24-12-2026 : 7 s lang deed het schrijven niets). Elke halve seconde opnieuw opzoeken. true : hij is er nog niet. */
        constexpr float HeldNearM = 30.0f;
        bool NotThere(const coop::game::PlayerState& st) {
            static std::uint64_t s_NextLook = 0;
            if (Dist(st.m_Pos, s_Far.m_Target) <= HeldNearM)
                return false;
            const std::uint64_t now = coop::clock::NowMs();
            if (now - s_Far.m_Since >= 300 && now >= s_NextLook) {
                s_NextLook = now + 500;
                int which = -1;
                const auto body = HavokBody(st, which);
                Logging.Log("[botw-coop] verre sprong : Link staat nog %.0f m van het doel, lichaam %s", static_cast<double>(Dist(st.m_Pos, s_Far.m_Target)),
                    body == 0 ? "niet gevonden" : body == s_Body ? "zelfde" : "vernieuwd");
                if (body != 0 && s_VtableOk)
                    s_Body = body;
            }
            return true;
        }

        void FarEnd(bool landed, const char* why);
        void FarFailed(const coop::game::PlayerState& st, const char* why);

        /* De partner, elk beeld bijgehouden : hoe lang hij al op iets vasts staat of los is, en waar hij laatst stond. */
        struct PeerFeet {
            std::uint64_t m_Track = 0;          /* andere speler, kaart of verbinding : opnieuw beginnen */
            std::uint64_t m_SolidSince = 0, m_AloftSince = 0;
            bool m_Known = false;
            float m_Ground[3] = {};
            float m_Last[3] = {};
            warp_rules::Trail m_Trail;          /* waar hij zelf net was */
            float m_Forward[2] = {};            /* zijn kijkrichting over de grond (x, z) ; aan een wand : naar de wand */
            std::uint8_t m_State = 0;
        };
        PeerFeet s_Peer;

        const char* HowText(warp_rules::Landing how) {
            return how == warp_rules::Landing::Air ? ", in de lucht" : how == warp_rules::Landing::Wall ? ", aan de wand" : "";
        }
        bool PartnerSpot(float target[3], float exact[3], warp_rules::Landing& landing);

        /* Plek naast de partner waar hij zelf net was, anders precies de zijne. Binnen beweegt soms de vloer (lift, Goddelijk
           Beest) : dan alleen een heel verse. */
        void BesidePartner(warp_rules::Trail::Kind kind, float out[3]) {
            char stage[64];
            const bool outside = coop::game::ReadStageKey(stage) && std::strcmp(stage, "MainField") == 0;
            const std::uint64_t age = kind == warp_rules::Trail::Solid && outside ? 600000 : 3000;
            const float* crumb = s_Peer.m_Trail.Find(s_Peer.m_Last, kind, coop::clock::NowMs(), age);
            std::memcpy(out, crumb != nullptr ? crumb : s_Peer.m_Last, 12);
        }

        /* Linkerstick van de mod (SteerStick) : x in de lage, y in de hoge 16 bits ; 0 : niets. Elk beeld opnieuw gevraagd. */
        std::atomic<std::uint32_t> s_Steer { 0 };
        std::atomic<std::uint64_t> s_OwnStickMs { 0 };  /* laatst dat de speler zelf stuurde */
        std::uint32_t s_SteerNow = 0;

        void Steer(float x, float z) {
            float cx = 0.0f, cz = 0.0f;
            if (!coop::game::ReadCameraHeading(cx, cz))
                return;
            const auto stick = warp_rules::Toward(x, z, cx, cz);
            s_SteerNow = static_cast<std::uint16_t>(stick.m_X) | static_cast<std::uint32_t>(static_cast<std::uint16_t>(stick.m_Y)) << 16;
        }

        /* Alleen in het gecontroleerde lichaam (vtable), zoals Place. */
        void SetSpeed(const float velocity[3]) {
            if (s_VtableOk && BodyStillThere())
                std::memcpy(reinterpret_cast<void*>(s_Body + Body_Vel), velocity, 12);
        }

        /* Link kijkt dezelfde kant op als de partner. */
        void FaceLikePartner(const coop::game::PlayerState& st) {
            const float x = s_Peer.m_Forward[0], z = s_Peer.m_Forward[1];
            if (x * x + z * z < 0.5f)
                return;
            float* mtx = reinterpret_cast<float*>(st.m_PlayerActor + Actor_Mtx);
            const float turn[3][3] = { { z, 0.0f, x }, { 0.0f, 1.0f, 0.0f }, { -x, 0.0f, z } };
            for (int row = 0; row < 3; row++)
                std::memcpy(mtx + 4 * row, turn[row], sizeof(turn[row]));
        }

        /* Snelheid van de partner (m/s) over de laatste ~150 ms ; twee buren liggen soms 1 ms uit elkaar. */
        bool PartnerVelocity(float out[3]) {
            coop::session::Sample hist[coop::session::RemotePlayer::Ring];
            std::uint64_t updates = 0;
            const int n = coop::session::g_Remote.History(hist, updates);
            if (n < 2)
                return false;
            const auto& last = hist[n - 1];
            int from = n - 2;
            while (from > 0 && last.m_TimeMs - hist[from].m_TimeMs < 150)
                from--;
            const std::uint64_t ms = last.m_TimeMs - hist[from].m_TimeMs;
            if (last.m_TimeMs <= hist[from].m_TimeMs || ms < 40 || ms > 1000)
                return false;
            for (int i = 0; i < 3; i++)
                out[i] = (last.m_Mtx[3 + 4 * i] - hist[from].m_Mtx[3 + 4 * i]) * 1000.0f / static_cast<float>(ms);
            constexpr float MaxSpeed = 40.0f;
            return out[0] * out[0] + out[1] * out[1] + out[2] * out[2] <= MaxSpeed * MaxSpeed;
        }

        /*
         * Naast de zwevende partner is het zweefdoek net open : even meevliegen (wens 25-12-2026 : zelfde snelheid en richting).
         * CarryPushMs lang krijgt Link zijn snelheid, en zolang de speler niet zelf stuurt houdt de mod de stick zijn kant op.
         */
        constexpr std::uint64_t CarryPushMs = 400, CarryBackMs = 1200, CarryMs = 2500;
        constexpr float CarryApartM = 4.0f;
        int s_BackBeside = 0;                   /* hoe vaak bijgezet, voor het logboek */
        struct Carry {
            std::uint64_t m_Since = 0;          /* 0 : niet bezig */
            std::uintptr_t m_Actor = 0;
            float m_Partner = 0.0f;             /* zijn snelheid over de grond, voor het logboek */
        };
        Carry s_Carry;

        void StartCarry(const coop::game::PlayerState& st) {
            if (s_Peer.m_State != coop::anim_state::Glide)
                return;
            s_Carry = { coop::clock::NowMs(), st.m_PlayerActor, 0.0f };
        }

        /* In de lucht verplaatsen : IsTerrainReady geldt alleen voor de plek waar Link is (3 m), nooit voor een plek verderop, dus
           die vraag hield het bijzetten altijd tegen (25-12-2026 : 44 m achter de partner). De tegels eromheen liggen er wel. */
        constexpr float AirNearM = 60.0f;
        bool AirReady(const float here[3], const float there[3]) {
            return Dist(here, there) <= AirNearM && coop::game::IsTerrainReady(here);
        }

        /* Zet hem weer naast de zwevende partner als hij verder dan `apart` m weg is : tijdens het openen valt hij, en hij vloog
           door. Een keer schrijven bleef in het spel niet staan (25-12-2026 : 50 m te laag), dus de aanroeper herhaalt het. */
        bool BackBeside(const coop::game::PlayerState& st, float apart) {
            float beside[3];
            BesidePartner(warp_rules::Trail::Open, beside);
            const float d = Dist(beside, st.m_Pos);
            if (d <= apart || !BodyStillThere() || !AirReady(st.m_Pos, beside))
                return false;
            s_BackBeside++;
            return Place(st, beside, false);
        }

        void FollowCarry(const coop::game::PlayerState& st) {
            if (s_Carry.m_Since == 0)
                return;
            const std::uint64_t now = coop::clock::NowMs(), since = now - s_Carry.m_Since;
            float v[3] = {};
            const bool measured = PartnerVelocity(v);
            const float flat = std::sqrt(v[0] * v[0] + v[2] * v[2]);
            const bool own = s_OwnStickMs.load(std::memory_order_relaxed) > s_Carry.m_Since;
            if (since >= CarryMs || own || st.m_PlayerActor != s_Carry.m_Actor || coop::anim_state::Local() != coop::anim_state::Glide
                || s_Peer.m_State != coop::anim_state::Glide) {
                float mine[3] = {};
                if (BodyStillThere())
                    ReadAt(s_Body + Body_Vel, mine);
                const float* mtx = reinterpret_cast<const float*>(st.m_PlayerActor + Actor_Mtx);
                Logging.Log("[botw-coop] meevliegen : klaar na %lu ms%s, partner %.1f m/s, Link %.1f m/s, kijkrichting gelijk %.2f, %.1f m van hem, %d keer bijgezet", since,
                    own ? " (speler stuurt zelf)" : "", static_cast<double>(s_Carry.m_Partner),
                    static_cast<double>(std::sqrt(mine[0] * mine[0] + mine[2] * mine[2])),
                    static_cast<double>(mtx[2] * s_Peer.m_Forward[0] + mtx[10] * s_Peer.m_Forward[1]),
                    static_cast<double>(Dist(st.m_Pos, s_Peer.m_Last)), s_BackBeside);
                s_BackBeside = 0;
                s_Carry = {};
                return;
            }
            const bool back = since < CarryBackMs && BackBeside(st, CarryApartM);
            if (!measured || flat < 1.0f)
                return;
            s_Carry.m_Partner = flat;
            if (back || since < CarryPushMs) {
                FaceLikePartner(st);
                SetSpeed(v);
            }
            Steer(v[0] / flat, v[2] / flat);
        }

        /* Aan de wand onder de partner : vlak ervoor gehouden met de stick naar de wand, tot het spel hem laat grijpen. */
        constexpr std::uint64_t WallGrabMs = 2500;
        void FollowWall(const coop::game::PlayerState& st, std::uint8_t state, std::uint64_t since) {
            if (warp_rules::Climbing(state)) {
                Logging.Log("[botw-coop] teleport aan de wand : Link hangt na %lu ms, %.1f m van de partner", since, static_cast<double>(Dist(st.m_Pos, s_Peer.m_Last)));
                FarEnd(true, "aan de wand");
                return;
            }
            if (since < WallGrabMs) {
                FaceLikePartner(st);
                if (Dist(st.m_Pos, s_Far.m_Target) > 0.8f && BodyStillThere())
                    Place(st, s_Far.m_Target, false);
                const float push[3] = { s_Peer.m_Forward[0] * 3.0f, 0.0f, s_Peer.m_Forward[1] * 3.0f };
                SetSpeed(push);
                Steer(s_Peer.m_Forward[0], s_Peer.m_Forward[1]);
                return;
            }
            Logging.Log("[botw-coop] teleport aan de wand : niet gegrepen (houding %d), %s", state, s_Far.m_Retried ? "anders" : "nog eens op zijn plek");
            float target[3], exact[3];
            auto how = warp_rules::Landing::Ground;
            const bool spot = PartnerSpot(target, exact, how) && Dist(target, s_Far.m_Target) <= 150.0f;
            if (spot && (!s_Far.m_Retried || how != warp_rules::Landing::Wall)) {
                /* Tweede keer precies waar hij hangt ; klimt hij niet meer, dan zoals hij nu is. */
                s_Far.m_Retried = true;
                s_Far.m_How = how;
                std::memcpy(s_Far.m_Target, how == warp_rules::Landing::Wall ? s_Peer.m_Last : target, sizeof(s_Far.m_Target));
            } else if (HasGlider() && s_Far.m_Outside) {
                s_Far.m_How = warp_rules::Landing::Air;
                BesidePartner(warp_rules::Trail::Open, s_Far.m_Target);
            } else if (s_Peer.m_Known && Dist(s_Peer.m_Ground, s_Far.m_Target) <= warp_rules::FarGroundM) {
                s_Far.m_How = warp_rules::Landing::LastGround;
                std::memcpy(s_Far.m_Target, s_Peer.m_Ground, sizeof(s_Far.m_Target));
                s_Far.m_Target[1] += 0.5f;
            } else {
                FarFailed(st, "geen houvast bij de partner");
                return;
            }
            s_Far.m_There = false;
            s_Far.m_Since = coop::clock::NowMs();
            if (BodyStillThere())
                Place(st, s_Far.m_Target, false);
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
        void GuardShort(const coop::game::PlayerState& st, const float from[3], const float exact[3], bool outside, warp_rules::Landing how = warp_rules::Landing::Ground) {
            s_Far = {};
            s_Far.m_How = how;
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

        bool StartFar(const coop::game::PlayerState& st, const float from[3], const float target[3], const float exact[3], const char* why, warp_rules::Landing how = warp_rules::Landing::Ground) {
            /* Zo lang schrijven mag alleen in een lichaam dat zeker het goede is : vtable gecontroleerd. */
            int which = -1;
            if (HavokBody(st, which) == 0 || !s_VtableOk)
                return false;
            s_Far = {};
            s_Far.m_Actor = st.m_PlayerActor;
            s_Far.m_How = how;
            std::memcpy(s_Far.m_From, from, sizeof(s_Far.m_From));
            std::memcpy(s_Far.m_Exact, exact, sizeof(s_Far.m_Exact));
            s_Far.m_Life = coop::status::g_LocalLife.load();
            FarHold(st, target);
            Logging.Log("[botw-coop] verre sprong (%s%s) : van (%.1f, %.1f, %.1f) naar (%.1f, %.1f, %.1f), %.0f m, leven %d", why, HowText(how),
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
            s_Far.m_How = warp_rules::Landing::Ground;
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

        /* Knoppen die de mod even voor de speler indrukt (FilterPad) : X opent het zweefdoek, B stapt af. */
        constexpr std::uint64_t ButtonB = 0x2, ButtonX = 0x4;
        enum class Press : int { None, Glider, Dismount };
        std::atomic<int> s_Press { 0 };
        std::atomic<int> s_PressFrames { 0 };
        bool s_Wanted = false;      /* dit beeld nog gevraagd */

        void Want(Press press) {
            const int now = static_cast<int>(press);
            s_Wanted = press != Press::None;
            if (s_Press.load(std::memory_order_relaxed) == now) {
                s_PressFrames.fetch_add(1, std::memory_order_relaxed);
                return;
            }
            s_PressFrames.store(0, std::memory_order_relaxed);
            s_Press.store(now, std::memory_order_release);
        }

        constexpr std::uint64_t AirOpenMs = 4000;       /* zo lang mag het zweefdoek er over doen, */
        constexpr int AirOpenFrames = 90;               /* en minstens zoveel beelden (haperend spel) */
        constexpr std::uint64_t SafeMs = 4000;          /* geen schade tot zo lang na het neerzetten */
        constexpr std::uint64_t AirLandMs = 1500;       /* zo lang op iets vasts : toch meteen geland */
        constexpr float AirSinkM = 8.0f;                /* zoveel mag hij zakken tot het doek open is */
        constexpr float AirThereM = 25.0f;              /* zo dichtbij is hij aangekomen (hij valt al) */
        constexpr float AirFollowM = 150.0f;            /* zo ver mag hij doorgezweefd zijn terwijl de grond laadde */

        /* Losgelaten in de lucht : zweefdoek open. Een val telt zolang niet mee (ForgetFall). */
        void FollowAir(const coop::game::PlayerState& st) {
            const std::uint8_t state = coop::anim_state::Local();
            const std::uint64_t since = coop::clock::NowMs() - s_Far.m_Since;
            const float down = s_Far.m_Target[1] - st.m_Pos[1];
            /* Vlak na een reis verplaatst het spel hem pas later (24-12-2026 : 1,5 s nog op het reispunt, dus "geland", en daarna
               viel hij alsnog 236 m) : eerst zeker weten dat hij er is. */
            if (!s_Far.m_There) {
                if (Dist(st.m_Pos, s_Far.m_Target) <= AirThereM) {
                    s_Far.m_There = true;
                    s_Far.m_Since = coop::clock::NowMs();
                    if (since >= AirLandMs)
                        Logging.Log("[botw-coop] teleport in de lucht : pas na %lu ms op de plek", since);
                } else if (since >= AirOpenMs) {
                    FarFailed(st, "Link kwam niet op de plek aan");
                } else {
                    NotThere(st);
                    if (BodyStillThere())
                        Place(st, s_Far.m_Target, false);
                }
                return;
            }
            if (s_Far.m_How == warp_rules::Landing::Wall) {
                FollowWall(st, state, since);
                return;
            }
            if (state == coop::anim_state::Glide && since >= 300) {
                Logging.Log("[botw-coop] teleport in de lucht : zweefdoek open na %lu ms, %.1f m gevallen", since, static_cast<double>(down));
                StartCarry(st);
                FarEnd(true, "in de lucht");
            } else if (warp_rules::Solid(state) && since >= AirLandMs) {
                Logging.Log("[botw-coop] teleport in de lucht : geland na %lu ms, houding %d", since, state);
                FarEnd(true, "in de lucht");
            } else if (since >= AirOpenMs && s_PressFrames.load(std::memory_order_relaxed) >= AirOpenFrames) {
                Logging.Log("[botw-coop] teleport in de lucht : zweefdoek ging niet open, houding %d, %.1f m gevallen", state, static_cast<double>(down));
                FarFailed(st, "zweefdoek ging niet open");
            } else if (state != coop::anim_state::Glide) {
                Want(Press::Glider);
                if (s_Peer.m_State == coop::anim_state::Glide)
                    BackBeside(st, AirSinkM);
            }
        }


        /* Vlak voor het loslaten : hij zweefde intussen door, dus Link gaat naar waar hij nu is. false : te ver voor de grond die
           er ligt, dus op de nieuwe plek nog even vasthouden (een keer). */
        bool CatchUp(const coop::game::PlayerState& st) {
            float target[3], exact[3];
            auto how = warp_rules::Landing::Ground;
            if (!PartnerSpot(target, exact, how) || Dist(target, s_Far.m_Target) > AirFollowM)
                return true;
            const bool near = AirReady(s_Far.m_Target, target);
            if (!near && s_Far.m_Chased)
                return true;
            s_Far.m_Chased = true;
            Logging.Log("[botw-coop] teleport in de lucht : partner is %.0f m verder%s", static_cast<double>(Dist(target, s_Far.m_Target)),
                warp_rules::Aloft(how) ? HowText(how) : " en geland");
            std::memcpy(s_Far.m_Target, target, sizeof(s_Far.m_Target));
            std::memcpy(s_Far.m_Exact, exact, sizeof(s_Far.m_Exact));
            s_Far.m_How = how;
            Place(st, s_Far.m_Target, false);
            return near;
        }

        /* Elk beeld ; true zolang Link wordt vastgehouden (de rest van OnFrame wacht dan). */
        bool FollowFar(bool ready, const coop::game::PlayerState& st) {
            if (s_Far.m_Phase == FarJump::None)
                return false;
            coop::player_damage::g_SafeUntilMs.store(coop::clock::NowMs() + SafeMs, std::memory_order_relaxed);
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
                if (warp_rules::Aloft(s_Far.m_How)) {
                    FollowAir(st);
                    return s_Far.m_Phase == FarJump::Hold;
                }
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
            const bool away = NotThere(st);
            if (away && s_Far.m_Request && !s_Far.m_Back && !s_Far.m_Retried && now - s_Far.m_Since >= 500
                && s_TravelReadySince != 0 && now - s_TravelReadySince < ArrivalMs) {
                /* Achter het laadscherm zet het spel hem elk beeld terug op het reispunt. Doorduwen, en de lader wegsturen, hield dat
                   scherm 30 s vast (24-12-2026) : loslaten en zo nog eens. */
                Logging.Log("[botw-coop] verre sprong : het spel houdt Link nog op het reispunt (%lu ms na aankomst), straks opnieuw", now - s_TravelReadySince);
                s_Far = {};
                s_Req.m_NextTry = now + 1000;
                return false;
            }
            Place(st, s_Far.m_Target, false);
            const bool steered = s_Far.m_Outside && !away && coop::game::SteerWorldLoader(s_Far.m_Target);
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
            if (reasons != 0 || !terrain || away)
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
                if (warp_rules::Aloft(s_Far.m_How) && !s_Far.m_Back && !CatchUp(st)) {
                    s_Far.m_Since = now;
                    s_Far.m_ClearSince = 0;
                    return true;
                }
                s_Far.m_Phase = FarJump::Guard;
                s_Far.m_Since = now;
            }
            return s_Far.m_Phase == FarJump::Hold;
        }

        using warp_rules::OnFoot;
        using warp_rules::Riding;

        /* Laatste plek waar Link zelf op de grond stond : daarheen kan hij terug als hij vallend of klimmend vertrok. */
        float s_Ground[3] = {};
        std::uintptr_t s_GroundActor = 0;

        void WatchPartner() {
            coop::session::Sample prev, last;
            std::uint64_t updates = 0;
            if (!coop::session::g_Remote.Snapshot(prev, last, updates)) {
                s_Peer.m_SolidSince = s_Peer.m_AloftSince = 0;
                return;
            }
            if (last.m_Track != s_Peer.m_Track) {
                s_Peer = {};
                s_Peer.m_Track = last.m_Track;
            }
            const std::uint64_t now = coop::clock::NowMs();
            const std::uint8_t state = coop::anim_state::g_Remote.load();
            for (int i = 0; i < 3; i++)
                s_Peer.m_Last[i] = last.m_Mtx[3 + 4 * i];
            s_Peer.m_State = state;
            if (const float fx = last.m_Mtx[2], fz = last.m_Mtx[10], fl = std::sqrt(fx * fx + fz * fz); fl > 0.5f) {
                s_Peer.m_Forward[0] = fx / fl;
                s_Peer.m_Forward[1] = fz / fl;
            }
            /* Boog gespannen kan ook in de lucht : dan telt of hij zakt. */
            const bool solid = warp_rules::Solid(state)
                && !(state == coop::anim_state::Aim && std::fabs(last.m_Mtx[7] - prev.m_Mtx[7]) > 0.3f);
            s_Peer.m_Trail.Add(s_Peer.m_Last, solid ? warp_rules::Trail::Solid
                : warp_rules::Climbing(state) ? warp_rules::Trail::Wall : warp_rules::Trail::Open, now);
            if (solid) {
                s_Peer.m_AloftSince = 0;
                if (s_Peer.m_SolidSince == 0)
                    s_Peer.m_SolidSince = now;
                if (OnFoot(state)) {
                    s_Peer.m_Known = true;
                    std::memcpy(s_Peer.m_Ground, s_Peer.m_Last, sizeof(s_Peer.m_Ground));
                }
            } else {
                s_Peer.m_SolidSince = 0;
                if (s_Peer.m_AloftSince == 0)
                    s_Peer.m_AloftSince = now;
            }
        }

        warp_rules::Landing ChooseLanding() {
            const std::uint64_t now = coop::clock::NowMs();
            char stage[64];
            const bool outside = coop::game::ReadStageKey(stage) && std::strcmp(stage, "MainField") == 0;
            return warp_rules::Choose(s_Peer.m_SolidSince != 0 ? now - s_Peer.m_SolidSince + 1 : 0,
                s_Peer.m_AloftSince != 0 ? now - s_Peer.m_AloftSince + 1 : 0,
                s_Peer.m_Known ? Dist(s_Peer.m_Ground, s_Peer.m_Last) : -1.0f, outside && HasGlider(), s_Peer.m_State);
        }

        /* Waar wij nu bij de partner terecht kunnen ; onwaar : even wachten. exact : de tweede poging. */
        bool PartnerSpot(float target[3], float exact[3], warp_rules::Landing& landing) {
            landing = ChooseLanding();
            if (landing == warp_rules::Landing::Wait)
                return false;
            const float* spot = landing == warp_rules::Landing::LastGround ? s_Peer.m_Ground : s_Peer.m_Last;
            std::memcpy(exact, spot, 12);
            exact[1] += 0.5f;
            if (landing == warp_rules::Landing::LastGround) {
                std::memcpy(target, exact, 12);
                return true;
            }
            BesidePartner(landing == warp_rules::Landing::Ground ? warp_rules::Trail::Solid
                : landing == warp_rules::Landing::Wall ? warp_rules::Trail::Wall : warp_rules::Trail::Open, target);
            if (landing == warp_rules::Landing::Ground)
                target[1] += 0.3f;
            return true;
        }

        /* Terug kan altijd naar vaste grond : waar Link nu staat, of anders waar hij laatst stond. */
        void SafeOrigin(const coop::game::PlayerState& st, float from[3]) {
            const bool ownGround = !OnFoot(coop::anim_state::Local()) && s_GroundActor == st.m_PlayerActor && Dist(s_Ground, st.m_Pos) < 300.0f;
            std::memcpy(from, ownGround ? s_Ground : st.m_Pos, 12);
        }

        /* "<tekst> <partner> (<afstand> m)" */
        void SayPartner(const char* format, float d) {
            char msg[64];
            std::snprintf(msg, sizeof(msg), format, coop::net_probe::Name(coop::session::g_Remote.Id()).c, static_cast<int>(d));
            coop::notify::Post(msg);
        }

        /* Eerst oplossen in lichtdraden (warp_look.hpp), dan pas weg ; tot dan elk beeld opnieuw vragen, dus met de plek van nu. */
        bool Vanished(const coop::game::PlayerState& st) { return s_Req.m_ForCutscene || coop::warp_look::Leave(st); }

        /* Reis van het verzoek ; mislukt het vragen, dan straks nog eens. */
        bool RequestTravel(int index, const float link[3], const char* why, float d, const float* spot = nullptr, float yaw = 0.0f) {
            s_Req.m_Reason = nullptr;
            if (!StartTravel(index, link, why, spot, yaw)) {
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
                        if (!Vanished(st))
                            return;
                        RequestTravel(i, st.m_Pos, "partner buiten", dist, target, std::atan2(far.m_Mtx[2], far.m_Mtx[10]));
                        return;
                    }
                }
                WaitFor(Tr("partner is op een andere kaart", "partner is on another map"));
                return;
            }
            WaitFor(Tr("partner laadt nog", "partner is loading"));
        }

        /* Partner verder dan MaxDistance : reizen als dat duidelijk scheelt, anders springen. */
        void HandleFar(const coop::game::PlayerState& st, const coop::session::Sample& last, float d, const float exact[3], warp_rules::Landing how) {
            char stage[64];
            if (!coop::game::ReadStageKey(stage))
                return;
            const bool outside = std::strcmp(stage, "MainField") == 0;
            const bool canJump = coop::config::g_FarJump && outside && d <= FarMaxDistance;
            if ((canJump || (outside && s_Req.m_Travels < MaxTravels)) && !Vanished(st))
                return;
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
                /* Kan de sprong ook : alleen reizen als springen al mislukte. */
                const bool travel = i >= 0 && (!canJump || s_Req.m_Fails > 0);
                Logging.Log("[botw-coop] teleportverzoek : partner op %.0f m, punt op %.0f m van hem (%s), sprong %s -> %s",
                    static_cast<double>(d), static_cast<double>(toPartner), known ? "ontdekt" : "onontdekt",
                    canJump ? "kan" : "kan niet", travel ? "reizen" : canJump ? "springen" : "geen weg");
                if (travel) {
                    /* Zweeft of klimt hij, dan bij voorkeur laden waar hij laatst stond ; na het laden gaat het verzoek verder. */
                    const bool ground = warp_rules::Aloft(how) && s_Peer.m_Known && Dist(s_Peer.m_Ground, s_Peer.m_Last) <= warp_rules::FarGroundM;
                    float spot[3];
                    std::memcpy(spot, ground ? s_Peer.m_Ground : s_Target, sizeof(spot));
                    if (ground)
                        spot[1] += 0.5f;
                    RequestTravel(i, st.m_Pos, "partner", d, spot, std::atan2(s_Peer.m_Forward[0], s_Peer.m_Forward[1]));
                    s_NextChoice = 0;
                    return;
                }
            }
            if (s_Jump) {
                float from[3];
                SafeOrigin(st, from);
                s_NextChoice = 0;
                s_Req.m_Reason = nullptr;
                if (StartFar(st, from, s_Target, exact, "partner", how)) {
                    s_Far.m_Request = true;
                    if (!s_Req.m_JumpSaid)
                        SayPartner(Tr("Teleport naar %s (%d m)", "Teleporting to %s (%d m)"), d);
                    s_Req.m_JumpSaid = true;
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
        void HandleNear(const coop::game::PlayerState& st, const coop::session::Sample& last, float d, const float exact[3], warp_rules::Landing how) {
            s_Req.m_Reason = nullptr;
            if (!Vanished(st))
                return;
            const std::uint8_t local = coop::anim_state::Local();
            float from[3];
            SafeOrigin(st, from);
            Logging.Log("[botw-coop] teleportatie : van (%.2f, %.2f, %.2f) naar J%d (%.2f, %.2f, %.2f), %.1f m, houding %d%s",
                static_cast<double>(st.m_Pos[0]), static_cast<double>(st.m_Pos[1]), static_cast<double>(st.m_Pos[2]),
                coop::session::g_Remote.Id(), static_cast<double>(s_Target[0]), static_cast<double>(s_Target[1]), static_cast<double>(s_Target[2]),
                static_cast<double>(d), local, HowText(how));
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
            GuardShort(st, from, exact, coop::game::ReadStageKey(stage) && std::strcmp(stage, "MainField") == 0, how);
        }

        /* Elk beeld waarin Link vrij is : het verzoek een stap verder. */
        void FollowRequest(const coop::game::PlayerState& st) {
            const std::uint64_t now = coop::clock::NowMs();
            const int peer = coop::session::g_Remote.Id();
            if (peer != s_Req.m_Peer && coop::players::Many() && coop::net_probe::Online(s_Req.m_Peer)
                && coop::net_probe::g_Byes[s_Req.m_Peer & 15].load() == s_Req.m_Byes) {
                /* Nog niet onze maat : gevraagd (g_WantMate), zijn plek komt zo. */
                if (now > s_Req.m_Until || now - (s_Req.m_MateAt != 0 ? s_Req.m_MateAt : s_Req.m_Since) > MateWaitMs)
                    DropRequest("maat niet gekregen", Tr("Teleport vervallen: het duurde te lang", "Teleport cancelled: took too long"));
                return;
            }
            s_Req.m_MateAt = now;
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
                /* Zelf afstappen ; lukt dat na 3 s niet, dan vragen we het. */
                if (s_Req.m_RideSince == 0) {
                    s_Req.m_RideSince = now;
                    Logging.Log("[botw-coop] teleportverzoek : Link rijdt, de mod stapt af");
                }
                Want(Press::Dismount);
                if (now - s_Req.m_RideSince > 3000)
                    WaitFor(Tr("stap eerst af", "dismount first"));
                return;
            }
            s_Req.m_RideSince = 0;
            if ((coop::game::PauseReasons() & coop::game::PauseMenu) != 0)
                return;
            /* Zijn laadscherm staat er nog : het spel gooide een reis dan weg, en dat merkten we pas na 30 s (25-12-2026). */
            if (coop::game::PauseReasons() != 0)
                return;
            if (const Beast* b = PartnerBeastElsewhere()) {
                if (s_Req.m_Travels < MaxTravels && !Vanished(st))
                    return;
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
            /* Eerst weten waar we bij hem terecht kunnen, dan pas gaan : nooit bij een reispunt op hem wachten (melding 24-12-2026). */
            float exact[3];
            auto how = warp_rules::Landing::Ground;
            if (!PartnerSpot(s_Target, exact, how)) {
                WaitFor(Tr("partner springt of valt", "partner is jumping or falling"));
                return;
            }
            const float d = Dist(s_Target, st.m_Pos);
            if (s_Req.m_Travels > 0 && how == warp_rules::Landing::Ground && s_Aim.m_Used.exchange(0, std::memory_order_relaxed) > 0
                && Dist(s_Peer.m_Last, st.m_Pos) <= ThereM) {
                /* Het laadscherm bracht hem al bij de partner : alleen nog bewaken dat hij grond heeft. */
                Logging.Log("[botw-coop] reis : direct bij de partner aangekomen, op %.1f m", static_cast<double>(Dist(s_Peer.m_Last, st.m_Pos)));
                std::memcpy(s_Target, st.m_Pos, sizeof(s_Target));
                GuardShort(st, st.m_Pos, exact, true);
                return;
            }
            if (d > MaxDistance)
                HandleFar(st, last, d, exact, how);
            else
                HandleNear(st, last, d, exact, how);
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
                StartFar(st, st.m_Pos, target, target, "terug na filmpje");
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

    bool PartnerGround(float out[3]) {
        coop::session::Sample prev, last;
        std::uint64_t updates = 0;
        if (!coop::session::g_Remote.Snapshot(prev, last, updates))
            return false;
        for (int i = 0; i < 3; i++)
            out[i] = last.m_Mtx[3 + 4 * i];
        if (s_Peer.m_Track == last.m_Track && s_Peer.m_Known && Dist(s_Peer.m_Ground, out) <= 300.0f)
            std::memcpy(out, s_Peer.m_Ground, sizeof(s_Peer.m_Ground));
        return true;
    }

    void RequestReturn(const float pos[3], const char* why) {
        if (s_Req.m_Active || coop::minigame::Active())
            return; /* de speler wil zelf ergens heen */
        s_Return = {};
        s_Return.m_Active = true;
        std::memcpy(s_Return.m_Pos, pos, sizeof(s_Return.m_Pos));
        s_Return.m_Since = coop::clock::NowMs();
        s_Return.m_SaveLoads = coop::saves::ReadEvents().m_Loaded;
        Logging.Log("[botw-coop] %s : naar (%.1f, %.1f, %.1f)", why, static_cast<double>(pos[0]), static_cast<double>(pos[1]),
            static_cast<double>(pos[2]));
    }

    void Install() {
        constexpr std::uintptr_t FindStartPos = 0xcf5dac;
        StartPosHook::InstallAtOffset(FindStartPos);
    }

    bool SteerStick(int ownX, int ownY, int& x, int& y) {
        if (ownX > warp_rules::StickOwn || ownX < -warp_rules::StickOwn || ownY > warp_rules::StickOwn || ownY < -warp_rules::StickOwn)
            s_OwnStickMs.store(coop::clock::NowMs(), std::memory_order_relaxed);
        const auto steer = s_Steer.load(std::memory_order_acquire);
        if (steer == 0)
            return false;
        x = static_cast<std::int16_t>(steer & 0xffff);
        y = static_cast<std::int16_t>(steer >> 16);
        return true;
    }

    std::uint64_t FilterPad(std::uint64_t buttons) {
        constexpr std::uint64_t ReplayMs = 120;    /* duree de l'appui rendu */
        static std::uint64_t s_ReplayUntil = 0;
        static coop::HoldButton s_Stick;
        const std::uint64_t now = coop::clock::NowMs();
        const auto event = s_Stick.Feed((buttons & ButtonStickL) != 0, now);
        coop::tpa::NoteHold(coop::tpa::Left, event, s_Stick);
        if (event == coop::HoldButton::Event::Released && !s_Stick.Fired() && !coop::tpa::PickClick(coop::tpa::Left))
            s_ReplayUntil = now + ReplayMs; /* losgelaten voor de 1,5 s : een gewone klik, terug naar het spel */
        if (event == coop::HoldButton::Event::Fired) {
            /* tpa.hpp : met toestemming wordt het eerst een vraag aan de partner (behalve bij een uitnodiging naar een
               Divine Beast), en een open vraag van de partner wordt hiermee beantwoord. In de Proef van het Zwaard
               vragen we niets en zeggen we geen ja : de vraag van de partner verloopt dan of krijgt een nee. */
            const auto join = [](int to, const Beast* invite) {
                RequestJoin(to);
                if (invite != nullptr)
                    std::snprintf(s_Req.m_Invite, sizeof(s_Req.m_Invite), "%s", invite->m_Map);
            };
            const auto invited = [](int id) { return coop::config::g_BeastInvite ? BeastElsewhere(id) : nullptr; };
            if (coop::tpa::Picking()) {
                /* Aan wie : gekozen (drie of vier spelers). */
                if (const int to = coop::tpa::PickDone(coop::tpa::Left); to != 0) {
                    const Beast* invite = invited(to);
                    if (!coop::tpa::AskToGo(to, invite != nullptr))
                        join(to, coop::config::g_TpConsent ? invite : nullptr);
                }
            } else if (coop::transfers::AnswerHeld(true)) {
                /* Ja op een aangeboden voorwerp (transfers.cpp). */
            } else if (s_Req.m_Active && !coop::tpa::HasIncoming()) {
                /* Nog eens lang drukken : het wachtende verzoek stoppen. Een sprong of reis die al loopt maakt zichzelf af. */
                if (s_Travelling || s_Far.m_Phase != FarJump::None)
                    coop::notify::Post(Tr("Teleport is al bezig", "Teleport already in progress"));
                else
                    DropRequest("gestopt door de speler", Tr("Teleport gestopt", "Teleport cancelled"));
            } else if (!RefuseSwordTrial(!coop::players::Many())) {
                /* Drie of vier spelers : waar de ander is, telt pas als hij gekozen is (FollowRequest). */
                const bool asked = coop::tpa::HasIncoming();
                const Beast* invite = invited(coop::session::g_Remote.Id());
                int to = 0;
                if (!coop::tpa::OnHoldLeft(invite != nullptr, to))
                    join(to != 0 ? to : coop::session::g_Remote.Id(), !asked && coop::config::g_TpConsent ? invite : nullptr);
            }
        }
        buttons = !s_Stick.Active() && now < s_ReplayUntil ? buttons | ButtonStickL : buttons & ~ButtonStickL;
        const auto press = static_cast<Press>(s_Press.load(std::memory_order_acquire));
        const int frames = s_PressFrames.load(std::memory_order_relaxed);
        if (press == Press::Glider)
            buttons |= warp_rules::Tap(ButtonX, ButtonB, frames);
        else if (press == Press::Dismount)
            buttons |= warp_rules::Tap(ButtonB, ButtonX, frames);
        return buttons;
    }

    /* Speldraad : zegt een keer dat een speler (ook wie niet onze maat is) een Goddelijk Beest of heiligdom in ging. */
    void AnnounceBeast() {
        struct Said { int m_Id = 0; char m_Map[32] = {}; std::uint64_t m_LastSeen = 0; };
        static std::uint64_t s_NextCheck = 0;
        static Said s_Said[coop::players::Max];
        const std::uint64_t now = coop::clock::NowMs();
        if (now < s_NextCheck || !coop::config::g_BeastInvite)
            return;
        s_NextCheck = now + 1000;
        for (int i = 0; i < coop::players::Max; i++) {
            Said& said = s_Said[i];
            coop::players::Info info;
            if (!coop::players::g_Table.At(i, info)) {
                said = {};
                continue;
            }
            if (info.m_Id != said.m_Id) {
                said = {};
                said.m_Id = info.m_Id;
            }
            const Beast* b = BeastElsewhere(info.m_Id);
            if (b == nullptr) {
                /* Geen positie (menu, laadscherm, haperende verbinding) : pas na 30 s opnieuw aankondigen. */
                if (said.m_Map[0] != 0 && now - said.m_LastSeen > 30000)
                    said.m_Map[0] = 0;
                continue;
            }
            said.m_LastSeen = now;
            if (std::strcmp(b->m_Map, said.m_Map) == 0)
                continue;
            std::snprintf(said.m_Map, sizeof(said.m_Map), "%s", b->m_Map);
            char msg[96];
            std::snprintf(msg, sizeof(msg), b == &s_Shrine ? Tr("%s doet %s", "%s is doing %s") : Tr("%s is in %s", "%s is in %s"),
                coop::net_probe::Name(info.m_Id).c, b->m_Name);
            coop::notify::Post(msg);
            char keys[96];
            coop::notify::Post(coop::mouse_input::KeyText(keys, sizeof(keys), coop::notify::BannerChars, coop::mouse::Ask::Join) ? keys
                : Tr("Mee? Houd linker stick ingedrukt", "Join? Hold the left stick"));
            Logging.Log("[botw-coop] J%d in %s : uitnodiging getoond", info.m_Id, b->m_Map);
        }
    }

    void RequestJoinPartner(std::uint64_t limitMs) {
        RequestJoin(coop::session::g_Remote.Id(), limitMs);
    }

    void RequestJoin(int peer, std::uint64_t limitMs) {
        if (peer == 0) {
            coop::notify::Post(Tr("Teleport: geen partner online", "Teleport: no partner online"), coop::notify::TagNoPartner);
            return;
        }
        /* Van de baan af gaat met "Stoppen" in het menu : dan komt eerst zijn eigen save terug. */
        if (coop::minigame::Active()) {
            if (limitMs >= JoinLimitMs)
                coop::notify::Post(Tr("Eerst stoppen met de minigame", "Stop the minigame first"), coop::notify::TagMinigame);
            Logging.Log("[botw-coop] teleportverzoek geweigerd : er loopt een minigame");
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
        coop::session::g_WantMate.store(s_Req.m_Active && coop::players::Many() ? s_Req.m_Peer : 0, std::memory_order_relaxed);
        coop::game::PlayerState st;
        const bool ready = coop::game::ReadPlayer(st) && st.m_PlayerActor != 0 && coop::game::IsWorldReady();
        /* Dood of een andere save geladen : het verzoek geldt niet meer. */
        if (s_Req.m_Active && (coop::status::g_LocalLife.load() == 0 || coop::saves::ReadEvents().m_Loaded != s_Req.m_SaveLoads))
            DropRequest("dood of een save geladen", Tr("Teleport vervallen: vraag het opnieuw", "Teleport cancelled: ask again"));
        if (ready)
            WatchPartner();
        /* Alleen zolang iets er dit beeld nog om vraagt. */
        const auto pressed = s_Press.load(std::memory_order_relaxed);
        const struct Release {
            int m_Before;
            ~Release() { if (m_Before != 0 && !s_Wanted) Want(Press::None); s_Wanted = false; }
        } release { pressed };
        s_SteerNow = 0;
        if (ready)
            FollowCarry(st);
        const bool busy = FollowTravel(ready, st) || FollowFar(ready, st);
        s_Steer.store(s_SteerNow, std::memory_order_release);
        /* Het laden begint 2 tot 3 s na het verzoek. Komt het dan nog niet, dan is Link gewoon weer te zien (hij liep 20 s onzichtbaar
           rond, 26-12-2026) ; begint het later toch, dan reist hij alsnog. */
        const bool ignored = s_Travelling && !s_TravelSawLoading && s_Far.m_Phase == FarJump::None && coop::clock::NowMs() - s_TravelSince > LookWaitMs;
        coop::warp_look::OnFrame(ready, st, IsMovingLink() && !ignored, s_Req.m_Active && s_Far.m_Phase == FarJump::None && !ignored);
        if (busy)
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

    bool TravelTo(const float pos[3], float yaw, const char* why) {
        coop::game::PlayerState st;
        if (!coop::game::ReadPlayer(st) || st.m_PlayerActor == 0 || !coop::game::IsWorldReady() || s_Travelling || s_HoldLeft > 0
            || s_Far.m_Phase == FarJump::Hold)
            return false;
        float dist = 0.0f;
        const int i = NearestTravelPoint(pos, pos, 0.0f, dist);
        return i >= 0 && StartTravel(i, st.m_Pos, why, pos, yaw);
    }

    void Turn(float yaw) {
        coop::game::PlayerState st;
        if (!coop::game::ReadPlayer(st) || st.m_PlayerActor == 0 || !coop::game::IsWorldReady())
            return;
        float* mtx = reinterpret_cast<float*>(st.m_PlayerActor + Actor_Mtx);
        const float x = std::sin(yaw), z = std::cos(yaw);
        const float turn[3][3] = { { z, 0.0f, x }, { 0.0f, 1.0f, 0.0f }, { -x, 0.0f, z } };
        for (int row = 0; row < 3; row++)
            std::memcpy(mtx + 4 * row, turn[row], sizeof(turn[row]));
    }

    bool HasGlider() {
        const int glider = coop::flags::Query(coop::flags::Crc32("IsGet_PlayerStole2"));
        return glider >= 0 && (glider & 1) != 0;
    }

    void PressGlider() { Want(Press::Glider); }

    void DropRequests(const char* why) {
        DropRequest(why);
        s_Return = {};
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
        if (x >= 9400.0f && x < 9500.0f && coop::minigame::DebugCommand(static_cast<int>(x - 9400.0f)))
            return;
        if (x >= 9520.0f && x < 9530.0f && coop::minigame_ramp::DebugCommand(static_cast<int>(x - 9520.0f)))
            return;
#ifdef COOP_REMOTE_PAD
        if (x >= 9600.0f && x < 9630.0f && coop::key_tips::DebugCommand(static_cast<int>(x - 9600.0f)))
            return;
#endif
#ifdef COOP_TEST_KIT
        if (x >= 9500.0f && x < 9502.0f) {
            coop::test_switch::g_NoLuck.store(x < 9501.0f, std::memory_order_release);
            Logging.Log("[botw-coop] test : feeen, Mipha en Daruk %s", x < 9501.0f ? "uit" : "aan");
            return;
        }
        if (x >= 9510.0f && x < 9513.0f) {
            coop::test_switch::g_Command.store(static_cast<int>(x - 9510.0f) + coop::test_switch::MakeBomb, std::memory_order_release);
            return;
        }
        /* geldproef.sh : 9530 kopen, 9531 fontein, 9532 vinden (z = bedrag), 9533 automatisch opslaan, 9534 Link gaat dood. */
        if (x >= 9530.0f && x < 9535.0f) {
            if (z >= 0.0f && z < static_cast<float>(coop::test_switch::MoneyUnit))
                coop::test_switch::g_Money.store((static_cast<int>(x - 9530.0f) + coop::test_switch::Buy) * coop::test_switch::MoneyUnit + static_cast<int>(z),
                    std::memory_order_release);
            return;
        }
        /* kanonproef.sh : 9540 = een klap op de dichtstbijzijnde gevolgde schakelaar of hendel. */
        if (x >= 9540.0f && x < 9541.0f) {
            coop::switch_ai::g_TestStep.fetch_add(1, std::memory_order_release);
            return;
        }
#endif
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
        if (Dist(target, st.m_Pos) > Limit || !StartFar(st, st.m_Pos, target, target, "meetsprong"))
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
        if (coop::anim_state::g_Remote.load() == coop::anim_state::Glide)
            coop::player_damage::g_SafeUntilMs.store(coop::clock::NowMs() + 15000); /* proef : val zonder schade */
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
