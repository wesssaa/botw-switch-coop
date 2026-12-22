#include "warp.hpp"
#include "tpa.hpp"

#include "anim_state.hpp"
#include "clock.hpp"
#include "config.hpp"
#include "cutscene.hpp"
#include "game.hpp"
#include "notify.hpp"
#include "session.hpp"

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
        constexpr std::uint64_t HoldMs = 1500;
        constexpr float BehindPartnerM = 1.2f;
        constexpr float MaxDistance = 250.0f;
        constexpr int HoldFrames = 10;                  /* ecritures repetees apres la teleportation */

        std::uint64_t s_PressedSince = 0;
        bool s_Fired = false;
        bool s_Requested = false;
        std::uint64_t s_RequestedTrack = 0; /* 0 pour une nouvelle demande du joueur */
        /* Gesprek of filmpje bezig : het verzoek wacht, hooguit zo lang als cutscene.cpp op aansluiten wacht (JoinWaitMs). */
        constexpr std::uint64_t EventWaitMs = 60000;
        std::uint64_t s_WaitSince = 0;      /* 0 : er wacht niets */
        int s_WaitPeer = 0;                 /* partner bij het begin van het wachten */
        int s_HoldLeft = 0;
        std::uint64_t s_HoldTrack = 0; /* 0 pour un placement local */
        float s_Target[3] = {};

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
                if (readable && Dist(pos, st.m_Pos) <= 1.0f) {
                    which = i;
                    s_VtableOk = vtOk;
                    return candidates[i];
                }
            }
            return 0;
        }

        std::uintptr_t s_Body = 0;

        /*
         * Voyage lointain : au-dela de MaxDistance, voyage du jeu (chargement) vers le sanctuaire ou la
         * tour le plus proche du partenaire, puis, une fois le monde charge, teleportation courte s'il
         * est a portee. Points : config::GetTravelPoint (tools/build_travel_points.py).
         */
        constexpr std::uint64_t TravelNoLoadMs = 30000;   /* pas de chargement vu : le jeu a ignore la demande */
        constexpr std::uint64_t TravelSettleMs = 4000;    /* monde pret depuis 4 s avant la teleportation courte */
        bool s_Travelling = false;
        bool s_TravelSawLoading = false;
        std::uint64_t s_TravelTrack = 0; /* 0 pour un voyage d'essai */
        bool s_TravelJoinAfter = false;  /* Creature divine : a l'arrivee, teleportation courte vers le partenaire */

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

        /* Point de voyage le plus proche de `pos` a plus de minFromLink metres de Link (-1 si aucun). */
        int NearestTravelPoint(const float pos[3], const float link[3], float minFromLink, float& dist) {
            int best = -1;
            dist = 0.0f;
            const int n = coop::config::g_TravelPointCount.load(std::memory_order_acquire);
            for (int i = 0; i < n; i++) {
                const auto* t = coop::config::GetTravelPoint(i);
                if (t == nullptr || Dist(t->m_Pos, link) < minFromLink)
                    continue;
                const float d = Dist(t->m_Pos, pos);
                if (best < 0 || d < dist) {
                    best = i;
                    dist = d;
                }
            }
            return best;
        }

        bool StartTravel(int index, const float link[3], const char* why, std::uint64_t track = 0) {
            const auto* t = coop::config::GetTravelPoint(index);
            if (t == nullptr || !coop::game::ChangeStage(t->m_Map, t->m_StartPos)) {
                Logging.Log("[botw-coop] reis : verzoek onmogelijk (punt %d)", index);
                return false;
            }
            s_Travelling = true;
            s_TravelSawLoading = false;
            s_TravelJoinAfter = false;
            s_TravelSince = coop::clock::NowMs();
            s_TravelReadySince = 0;
            s_TravelIndex = index;
            s_TravelTrack = track;
            Logging.Log("[botw-coop] reis (%s) : %s %s, punt (%.1f, %.1f, %.1f), op %.0f m van Link", why, t->m_Map, t->m_StartPos,
                static_cast<double>(t->m_Pos[0]), static_cast<double>(t->m_Pos[1]), static_cast<double>(t->m_Pos[2]),
                static_cast<double>(Dist(t->m_Pos, link)));
            return true;
        }

        /* Suivi d'un voyage en cours ; true tant qu'il faut laisser le reste de OnFrame de cote. */
        bool FollowTravel(bool ready, const coop::game::PlayerState& st) {
            if (!s_Travelling)
                return false;
            const std::uint64_t now = coop::clock::NowMs();
            if (!ready) {
                if (!s_TravelSawLoading)
                    Logging.Log("[botw-coop] reis : laden begonnen (%lu ms na het verzoek)", now - s_TravelSince);
                s_TravelSawLoading = true;
                s_TravelReadySince = 0;
                s_Requested = false;
                s_WaitSince = 0;
                s_HoldLeft = 0;
                return true;
            }
            if (!s_TravelSawLoading) {
                if (now - s_TravelSince > TravelNoLoadMs) {
                    Logging.Log("[botw-coop] reis : geen laadbeurt in %lu ms, verzoek genegeerd door het spel", now - s_TravelSince);
                    coop::notify::Post(Tr("Reizen: geweigerd door spel, probeer opnieuw", "Travel: game refused, try again"));
                    s_Travelling = false;
                    s_TravelJoinAfter = false;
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
            if (s_TravelJoinAfter) {
                /* Entree dans la Creature divine du partenaire : on le rejoint s'il est a portee. */
                s_TravelJoinAfter = false;
                s_RequestedTrack = 0;
                s_Requested = true;
                return false;
            }
            /* La demande de rapprochement n'est valable que pour le partenaire suivi au départ. */
            s_RequestedTrack = s_TravelTrack;
            s_Requested = s_RequestedTrack != 0;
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

    }

    std::uint64_t FilterPad(std::uint64_t buttons) {
        constexpr std::uint64_t TapMs = 350;       /* relache avant : appui court rendu au jeu */
        constexpr std::uint64_t ReplayMs = 120;    /* duree de l'appui rendu */
        static std::uint64_t s_ReplayUntil = 0;
        const std::uint64_t now = coop::clock::NowMs();
        if ((buttons & ButtonStickL) == 0) {
            static int s_Logged = 0;
            if (s_PressedSince != 0 && !s_Fired && now - s_PressedSince < TapMs) {
                s_ReplayUntil = now + ReplayMs;
                if (s_Logged++ < 10)
                    Logging.Log("[botw-coop] teleportatie : korte druk (%lu ms) teruggegeven aan het spel", now - s_PressedSince);
            } else if (s_PressedSince != 0 && !s_Fired && s_Logged++ < 10) {
                Logging.Log("[botw-coop] teleportatie : klik losgelaten na %lu ms, geen korte druk en geen vasthouden", now - s_PressedSince);
            }
            s_PressedSince = 0;
            s_Fired = false;
            return now < s_ReplayUntil ? (buttons | ButtonStickL) : buttons;
        }
        if (s_PressedSince == 0)
            s_PressedSince = now;
        if (!s_Fired && now - s_PressedSince >= HoldMs) {
            s_Fired = true;
            /* tpa.hpp : met toestemming wordt het eerst een vraag aan de partner (behalve bij een uitnodiging naar een
               Divine Beast), en een open vraag van de partner wordt hiermee beantwoord. In de Proef van het Zwaard
               vragen we niets en zeggen we geen ja : de vraag van de partner verloopt dan of krijgt een nee. */
            if (!RefuseSwordTrial() && !coop::tpa::OnHoldLeft(coop::config::g_BeastInvite && PartnerBeastElsewhere() != nullptr))
                RequestJoinPartner();
        }
        return buttons & ~ButtonStickL;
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

    void RequestJoinPartner() {
        s_RequestedTrack = 0;
        s_Requested = true;
    }

    bool IsBusy() {
        return s_Requested || s_Travelling || s_HoldLeft > 0;
    }

    void OnFrame() {
        coop::game::PlayerState st;
        const bool ready = coop::game::ReadPlayer(st) && st.m_PlayerActor != 0 && coop::game::IsWorldReady();
        if (FollowTravel(ready, st))
            return;
        if (!ready) {
            s_Requested = false;
            s_WaitSince = 0;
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
        if (!s_Requested) {
            s_WaitSince = 0;
            return;
        }
        if (RefuseSwordTrial()) {
            s_Requested = false;
            return;
        }
        if (coop::cutscene::IsEventActive()) {
            const std::uint64_t now = coop::clock::NowMs();
            if (s_WaitSince == 0) {
                s_WaitSince = now;
                s_WaitPeer = coop::session::g_Remote.Id();
                Logging.Log("[botw-coop] teleportatie : gesprek of filmpje bezig, verzoek uitgesteld");
            } else if (now - s_WaitSince > EventWaitMs) {
                Logging.Log("[botw-coop] teleportatie : na %lu ms nog steeds een gesprek of filmpje, vervallen", now - s_WaitSince);
                coop::notify::Post(Tr("Teleport vervallen: gesprek duurt te lang", "Teleport cancelled: event took too long"));
                s_Requested = false;
            }
            return;
        }
        s_Requested = false;
        const bool waited = s_WaitSince != 0;
        s_WaitSince = 0;
        if (waited && s_WaitPeer != coop::session::g_Remote.Id()) {
            /* Het verzoek gold voor de partner van toen. */
            coop::notify::Post(Tr("Teleport vervallen: partner is weg", "Teleport cancelled: partner left"));
            return;
        }
        if (const std::uint8_t ride = coop::anim_state::Local(); ride == coop::anim_state::Horse
            || ride == coop::anim_state::Bike || ride == coop::anim_state::Wheelie) {
            coop::notify::Post(Tr("Teleport: stap eerst af", "Teleport: dismount first"));
            return;
        }

        coop::session::Sample prev, last;
        std::uint64_t updates = 0;
        if (s_RequestedTrack == 0) {
            if (const Beast* b = PartnerBeastElsewhere()) {
                if (coop::game::ChangeStage(b->m_Map, b->m_Entry)) {
                    s_Travelling = true;
                    s_TravelSawLoading = false;
                    s_TravelSince = coop::clock::NowMs();
                    s_TravelReadySince = 0;
                    s_TravelIndex = -1;
                    s_TravelTrack = 0;
                    s_TravelJoinAfter = true;
                    Logging.Log("[botw-coop] reis : mee met de partner naar %s %s", b->m_Map, b->m_Entry);
                    char msg[64];
                    std::snprintf(msg, sizeof(msg), Tr("Mee naar %s", "Heading to %s"), b->m_Name);
                    coop::notify::Post(msg);
                } else {
                    coop::notify::Post(Tr("Mee naar Divine Beast: lukt nu niet", "Heading to Divine Beast: not possible now"));
                }
                return;
            }
        }
        if (s_RequestedTrack == 0 && !coop::session::g_Remote.Snapshot(prev, last, updates)) {
            /* Wij binnen (shrine, grot), de partner buiten: reizen naar het reispunt het dichtst bij hem; daarna
               volgt FollowTravel met het gewone aansluiten als hij dichtbij genoeg is. */
            char remoteStage[64];
            char here[64];
            coop::session::Sample far;
            if (coop::session::g_Remote.SnapshotAnyStage(remoteStage, far) && std::strcmp(remoteStage, "MainField") == 0
                && coop::game::ReadStageKey(here) && std::strcmp(here, "MainField") != 0) {
                const float target[3] = { far.m_Mtx[3], far.m_Mtx[7], far.m_Mtx[11] };
                float toPartner = 0.0f;
                const int i = NearestTravelPoint(target, target, 0.0f, toPartner);
                if (i >= 0 && StartTravel(i, target, "partenaire buiten", far.m_Track)) {
                    char msg[64];
                    std::snprintf(msg, sizeof(msg), Tr("Reis naar %s", "Traveling to %s"), coop::net_probe::Name(coop::session::g_Remote.Id()).c);
                    coop::notify::Post(msg);
                    return;
                }
            }
        }
        if (!coop::session::g_Remote.Snapshot(prev, last, updates)
            || (s_RequestedTrack != 0 && s_RequestedTrack != last.m_Track)) {
            /* Alleen "geen partner online" krijgt het label (dat bericht wordt weggehaald zodra de partner er is). */
            if (coop::session::g_Remote.IsActive())
                coop::notify::Post(Tr("Teleport: positie van partner hier onbekend", "Teleport: partner position unknown here"));
            else
                coop::notify::Post(Tr("Teleport: geen partner online", "Teleport: no partner online"), coop::notify::TagNoPartner);
            return;
        }
        s_Target[0] = last.m_Mtx[3];
        s_Target[1] = last.m_Mtx[7] + 0.5f;
        s_Target[2] = last.m_Mtx[11];
        /* 1,2 m achter de partner (tegen zijn kijkrichting in : daar kwam hij meestal vandaan, dus begaanbaar). Precies
           op hem verborg remote_actor de pop tot jullie uit elkaar liepen (melding 21-12-2026 : "rendert niet gelijk"). */
        if (const float fx = last.m_Mtx[2], fz = last.m_Mtx[10], fl = std::sqrt(fx * fx + fz * fz); fl > 0.5f) {
            s_Target[0] -= fx / fl * BehindPartnerM;
            s_Target[2] -= fz / fl * BehindPartnerM;
        }
        const float d = Dist(s_Target, st.m_Pos);
        char msg[64];
        if (d > MaxDistance) {
            /* Voyage du jeu vers le sanctuaire ou la tour le plus proche du partenaire, s'il rapproche. */
            float toPartner = 0.0f;
            char stage[64];
            const bool overworld = coop::game::ReadStageKey(stage) && std::strcmp(stage, "MainField") == 0;
            const int i = overworld ? NearestTravelPoint(s_Target, st.m_Pos, 0.0f, toPartner) : -1;
            if (i >= 0 && toPartner + 50.0f < d && StartTravel(i, st.m_Pos, "partenaire", last.m_Track)) {
                std::snprintf(msg, sizeof(msg), Tr("Reis naar %s (%d m)", "Traveling to %s (%d m)"), coop::net_probe::Name(coop::session::g_Remote.Id()).c, static_cast<int>(d));
                coop::notify::Post(msg);
                return;
            }
            std::snprintf(msg, sizeof(msg), Tr("Teleport: partner te ver weg (%d m)", "Teleport: partner too far (%d m)"), static_cast<int>(d));
            coop::notify::Post(msg);
            return;
        }
        Logging.Log("[botw-coop] teleportatie : van (%.2f, %.2f, %.2f) naar J%d (%.2f, %.2f, %.2f), %.1f m",
            static_cast<double>(st.m_Pos[0]), static_cast<double>(st.m_Pos[1]), static_cast<double>(st.m_Pos[2]),
            coop::session::g_Remote.Id(), static_cast<double>(s_Target[0]), static_cast<double>(s_Target[1]), static_cast<double>(s_Target[2]),
            static_cast<double>(d));
        if (!Place(st, s_Target, true)) {
            coop::notify::Post(Tr("Teleport lukt nu niet, probeer zo opnieuw", "Teleport not possible now, try again soon"));
            return;
        }
        s_HoldLeft = HoldFrames;
        s_HoldTrack = last.m_Track;
        std::snprintf(msg, sizeof(msg), Tr("Geteleporteerd naar %s (%d m)", "Teleported to %s (%d m)"), coop::net_probe::Name(coop::session::g_Remote.Id()).c, static_cast<int>(d));
        coop::notify::Post(msg);
    }

    bool PlaceAt(float x, float y, float z, const char* why) {
        coop::game::PlayerState st;
        if (!coop::game::ReadPlayer(st) || st.m_PlayerActor == 0 || !coop::game::IsWorldReady() || s_Travelling)
            return false;
        const float target[3] = { x, y, z };
        const float d = Dist(target, st.m_Pos);
        if (d > MaxDistance)
            return false;
        std::memcpy(s_Target, target, sizeof(target));
        if (!Place(st, s_Target, true))
            return false;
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
