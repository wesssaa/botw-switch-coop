#include "net_probe.hpp"
#include "map_share.hpp"
#include "minigame.hpp"
#include "minigame_guard.hpp"
#include "puppet_look.hpp"
#include "pop_lines.hpp"
#include "pops.hpp"
#include "players.hpp"
#include "player_rows.hpp"
#include "pvp.hpp"
#include "tpa.hpp"
#include "worlds.hpp"
#include "item_share.hpp"
#include "gesture.hpp"
#include "host_wait.hpp"
#include "korok_reset.hpp"
#include "item_share_rules.hpp"
#include "moon_sync.hpp"
#include "sky_sync.hpp"
#include "quest_share.hpp"
#include "quest_share_rules.hpp"
/* Meldingen worden bewust afgekapt (balk van max. 46 tekens). */
#pragma GCC diagnostic ignored "-Wformat-truncation"
#include "anim_state.hpp"
#include "arrows.hpp"
#include "notify.hpp"
#include "revive.hpp"
#include "status.hpp"
#include "gear.hpp"
#include "vehicle.hpp"
#include "horse.hpp"
#include "weapons.hpp"
#include "bombs.hpp"
#include "burning.hpp"
#include "campfire.hpp"
#include "fire.hpp"
#include "enemy_presence.hpp"
#include "night_enemies.hpp"
#include "presence_rules.hpp"
#include "night_rules.hpp"
#include "ice.hpp"
#include "rune_share.hpp"
#include "switches.hpp"
#include "vanish.hpp"
#include "torches.hpp"
#include "trees.hpp"
#include "grass.hpp"
#include "gyro.hpp"
#include "switch_ai.hpp"
#include "champion_fx.hpp"
#include "config.hpp"
#include "beast_rotate.hpp"
#include "critter_rules.hpp"
#include "critters.hpp"
#include "cutscene.hpp"
#include "dialogue.hpp"
#include "dialogue_rules.hpp"
#include "enemy_life.hpp"
#include "flags.hpp"
#include "clock.hpp"
#include "dynsym.hpp"
#include "game.hpp"
#include "session.hpp"
#include "shock.hpp"
#include "key_command.hpp"
#include "key_icons.hpp"
#include "mouse_input.hpp"
#include "mouse_moves.hpp"
#include "protocol.hpp"
#include "ruta_telemetry.hpp"
#include "saves.hpp"
#include "transfers.hpp"
#include "encounters.hpp"
#include "rupees.hpp"
#include "sha256.hpp"

#include "lib.hpp"
#include <lib/log/logger_mgr.hpp>
#include <lib/util/sys/modules.hpp>

#include <atomic>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstring>

using coop::config::Tr;

namespace coop::net_probe {

    namespace {

        /* Relais par defaut : tools/relay.py sur le PC hote. (Configurable plus tard.) */
        /* Adresse du relais : coop::config (fichier sd:/botw-coop/config.txt, sinon 127.0.0.1:47800). */
        const std::uint8_t* const HostIp = coop::config::g_HostIp;
        #define HostPort (coop::config::g_HostPort)

        constexpr std::uint32_t TickMs            = 100;  /* cadence d'envoi : 10 Hz */
        constexpr std::uint32_t ReconnectEveryMs  = 3000;
        constexpr std::uint32_t StatusEveryTicks  = 50;   /* resume dans le log toutes les 5 s */

        /*
         * Signatures : noms mangles releves dans le sdk de BOTW 1.9.0 le 2026-11-10
         * (NOTES.md, "Symboles reseau"). Usage calque sur src/tcp.cpp de botw-symbols.
         */
        using ResultFn0        = std::uint32_t (*)();
        using VoidFn0          = void (*)();
        using BoolFn0          = bool (*)();
        using IntFn0           = int (*)();
        using SocketInitFn     = std::uint32_t (*)(void* pool, std::size_t poolSize, std::size_t allocPoolSize, int concurrency);
        using SocketFn         = int (*)(int domain, int type, int protocol);
        using ConnectFn        = int (*)(int fd, const void* addr, std::uint32_t addrLen);
        using SetSockOptFn     = int (*)(int fd, int level, int option, const void* value, std::uint32_t len);
        using SendFn           = long (*)(int fd, const void* buf, std::size_t len, int flags);
        using RecvFn           = long (*)(int fd, void* buf, std::size_t len, int flags);
        using RecvFromFn       = long (*)(int fd, void* buf, std::size_t len, int flags, void* addr, std::uint32_t* addrLen);
        using CloseFn          = int (*)(int fd);
        using PollFn           = int (*)(void* fds, std::size_t count, int timeoutMs);
        using CreateThreadFn   = std::uint32_t (*)(void* thread, void (*func)(void*), void* arg, void* stack, std::size_t stackSize, int priority);
        using StartThreadFn    = void (*)(void* thread);
        using SleepThreadFn    = void (*)(std::int64_t timeSpanNanoseconds);

        struct Api {
            ResultFn0      m_NifmInitialize;
            VoidFn0        m_NifmSubmitAndWait;
            BoolFn0        m_SocketIsInitialized;
            SocketInitFn   m_SocketInitialize;
            SocketFn       m_Socket;
            ConnectFn      m_Connect;
            SetSockOptFn   m_SetSockOpt = nullptr; /* optionnel : TCP_NODELAY */
            SendFn         m_Send;
            RecvFn         m_Recv;
            RecvFromFn     m_RecvFrom = nullptr; /* optioneel : lezen zonder te wachten */
            CloseFn        m_Close;
            IntFn0         m_GetLastErrno;
            PollFn         m_Poll;
            CreateThreadFn m_CreateThread;
            StartThreadFn  m_StartThread;
            SleepThreadFn  m_SleepThread;
        };

        Api s_Api {};

        /*
         * Om de beurt. Ryujinx (gezien in 1.4.18, Sdk/Sf/CommandHandler.cs) heeft per soort opdracht een HipcCommandProcessor die alle
         * draden delen, met daarin de adressen van de buffers. Doen twee draden tegelijk een RecvFrom, dan krijgt de ene het adres van de
         * andere : gegevens raken weg, en is dat adres net vrijgegeven, dan valt heel Ryujinx om (NullReferenceException in Client.RecvFrom,
         * drie keer op 27-12-2026 met de muis en de knopplaatjes naast de relay). Dus elke soort hooguit een keer tegelijk. Per soort een
         * eigen slot : een Connect naar een dichte poort duurt 2 s en mag het lezen niet ophouden. GetLastErrno blijft van de eigen draad.
         */
        class Turn {
        public:
            explicit Turn(std::atomic_flag& busy) : m_Busy(busy) {
#ifdef COOP_TEST_KIT
                if (!coop::config::g_SocketTurns.load(std::memory_order_relaxed))
                    return;
#endif
                for (unsigned tries = 0; m_Busy.test_and_set(std::memory_order_acquire); tries++)
                    if (tries >= 16)
                        s_Api.m_SleepThread(100000);   /* 0,1 ms */
                m_Held = true;
            }
            ~Turn() {
                if (m_Held)
                    m_Busy.clear(std::memory_order_release);
            }
            Turn(const Turn&) = delete;
            Turn& operator=(const Turn&) = delete;

        private:
            std::atomic_flag& m_Busy;
            bool m_Held = false;
        };

        /* De opdracht van het spel zelf, met een beurt eromheen. */
        template<auto Member, typename Fn> struct InTurn;
        template<auto Member, typename R, typename... A>
        struct InTurn<Member, R (*)(A...)> {
            static inline R (*s_Real)(A...) = nullptr;
            static inline std::atomic_flag s_Busy {};
            static R Call(A... args) {
                const Turn turn(s_Busy);
                return s_Real(args...);
            }
            static void Wrap() {
                if (s_Api.*Member == nullptr || s_Api.*Member == &Call)
                    return;
                s_Real = s_Api.*Member;
                s_Api.*Member = &Call;
            }
        };

        void TakeTurns() {
            InTurn<&Api::m_Socket, SocketFn>::Wrap();
            InTurn<&Api::m_Connect, ConnectFn>::Wrap();
            InTurn<&Api::m_SetSockOpt, SetSockOptFn>::Wrap();
            InTurn<&Api::m_Send, SendFn>::Wrap();
            InTurn<&Api::m_Recv, RecvFn>::Wrap();
            InTurn<&Api::m_RecvFrom, RecvFromFn>::Wrap();
            InTurn<&Api::m_Close, CloseFn>::Wrap();
            InTurn<&Api::m_Poll, PollFn>::Wrap();
        }

        template<typename T>
        bool Resolve(T& out, const char* name) {
            const auto addr = coop::dynsym::Find(name);
            if (addr == 0) {
                Logging.Log("[botw-coop] net: symbool niet gevonden : %s", name);
                return false;
            }
            out = reinterpret_cast<T>(addr);
            return true;
        }

        bool ResolveAll() {
            bool ok = true;
            ok &= Resolve(s_Api.m_NifmInitialize,      "_ZN2nn4nifm10InitializeEv");
            ok &= Resolve(s_Api.m_NifmSubmitAndWait,   "_ZN2nn4nifm27SubmitNetworkRequestAndWaitEv");
            ok &= Resolve(s_Api.m_SocketIsInitialized, "_ZN2nn6socket13IsInitializedEv");
            ok &= Resolve(s_Api.m_SocketInitialize,    "_ZN2nn6socket10InitializeEPvmmi");
            ok &= Resolve(s_Api.m_Socket,              "_ZN2nn6socket6SocketEiii");
            ok &= Resolve(s_Api.m_Connect,             "_ZN2nn6socket7ConnectEiPK8sockaddrj");
            ok &= Resolve(s_Api.m_Send,                "_ZN2nn6socket4SendEiPKvmi");
            ok &= Resolve(s_Api.m_Recv,                "_ZN2nn6socket4RecvEiPvmi");
            ok &= Resolve(s_Api.m_Close,               "_ZN2nn6socket5CloseEi");
            ok &= Resolve(s_Api.m_GetLastErrno,        "_ZN2nn6socket12GetLastErrnoEv");
            ok &= Resolve(s_Api.m_Poll,                "_ZN2nn6socket4PollEP6pollfdmi");
            /* Optionnel : sans lui, Nagle peut retarder les petits messages (positions) jusqu'a l'ACK du relais. */
            s_Api.m_SetSockOpt = reinterpret_cast<SetSockOptFn>(coop::dynsym::Find("_ZN2nn6socket10SetSockOptEiiiPKvj"));
            s_Api.m_RecvFrom = reinterpret_cast<RecvFromFn>(coop::dynsym::Find("_ZN2nn6socket8RecvFromEiPvmiP8sockaddrPj"));
            ok &= Resolve(s_Api.m_CreateThread,        "_ZN2nn2os12CreateThreadEPNS0_10ThreadTypeEPFvPvES3_S3_mi");
            ok &= Resolve(s_Api.m_StartThread,         "_ZN2nn2os11StartThreadEPNS0_10ThreadTypeE");
            ok &= Resolve(s_Api.m_SleepThread,         "_ZN2nn2os11SleepThreadENS_8TimeSpanE");
            if (ok)
                TakeTurns();
            return ok;
        }

        /* Memoire statique : pas de dependance a l'allocateur du jeu. */
        constexpr std::size_t SocketPoolSize      = 0x100000; /* valeurs de botw-symbols/src/tcp.cpp */
        constexpr std::size_t SocketAllocPoolSize = 0x20000;
        constexpr std::size_t ThreadStackSize     = 0x20000;

        alignas(0x1000) std::uint8_t s_SocketPool[SocketPoolSize];
        alignas(0x1000) std::uint8_t s_ThreadStack[ThreadStackSize];
        /* nn::os::ThreadType est opaque pour nous : taille volontairement large. */
        alignas(0x10)   std::uint8_t s_ThreadStorage[0x400];

        /* sockaddr_in au format BSD (avec champ de longueur), comme dans libnx. */
        struct SockAddrIn {
            std::uint8_t  m_Len;
            std::uint8_t  m_Family;
            std::uint8_t  m_PortBe[2];
            std::uint8_t  m_Addr[4];
            std::uint8_t  m_Zero[8];
        };
        static_assert(sizeof(SockAddrIn) == 16);

        /* struct pollfd au format BSD (int, short, short) ; POLLIN = 0x0001. */
        struct PollFd {
            int   m_Fd;
            short m_Events;
            short m_Revents;
        };

        constexpr int   AfInet     = 2;
        constexpr int   SockStream = 1;
        constexpr int   SockDgram  = 2;
        constexpr short PollIn     = 0x0001;
        constexpr short PollOut    = 0x0004;

        void SleepMs(std::int64_t ms) {
            /* nn::TimeSpan = nanosecondes sur 64 bits, par valeur (verifie : NOTES 1 quater). */
            s_Api.m_SleepThread(ms * 1000000LL);
        }

        /* Hoe vaak de muis en de knopplaatjes lezen. De proef kan het veel vaker laten doen (Turn). */
        std::int64_t ReadEvery(std::int64_t ms) {
#ifdef COOP_TEST_KIT
            if (coop::config::g_SocketStress.load(std::memory_order_relaxed))
                return 0;
#endif
            return ms;
        }

        int ConnectDesktop(unsigned port, int type) {
            const int fd = s_Api.m_Socket(AfInet, type, 0);
            if (fd < 0)
                return -1;
            const SockAddrIn address {sizeof(SockAddrIn), AfInet,
                {static_cast<std::uint8_t>(port >> 8), static_cast<std::uint8_t>(port)}, {127, 0, 0, 1}, {}};
            if (s_Api.m_Connect(fd, &address, sizeof(address)) == 0)
                return fd;
            s_Api.m_Close(fd);
            return -1;
        }

        void SendDesktopDialogue(unsigned port, std::uint64_t now) {
            static int fd = -1;
            static std::uint64_t lastSent = 0, retryAt = 0, sentTrack = 0;
            coop::dialogue::Spectator dialogue;
            if (now < retryAt || !coop::dialogue::g_Spectator.TryLoad(dialogue) || dialogue.m_At <= lastSent)
                return;
            if (fd < 0 && (fd = ConnectDesktop(port, SockStream)) < 0) {
                retryAt = now + 2000;
                return;
            }
            char data[1152];
            int length = 0;
            if (dialogue.m_From > 0) {
                if (sentTrack != 0 && sentTrack != dialogue.m_PeerTrack)
                    length = std::snprintf(data, sizeof(data), "HUDD RESET\n");
                length += std::snprintf(data + length, sizeof(data) - length, "HUDD %d %u %u %u ",
                    dialogue.m_From, dialogue.m_Conversation, dialogue.m_Page, dialogue.m_Mode);
                constexpr char Hex[] = "0123456789abcdef";
                for (const auto* p = reinterpret_cast<const unsigned char*>(dialogue.m_Text); *p; ++p) {
                    data[length++] = Hex[*p >> 4];
                    data[length++] = Hex[*p & 15];
                }
            } else {
                length = std::snprintf(data, sizeof(data), "HUDD HIDE");
            }
            data[length++] = '\n';
            if (dialogue.m_From > 0 && dialogue.m_Reveal != coop::dialogue::RevealUnknown)
                length += std::snprintf(data + length, sizeof(data) - length, "HUDR %d %u %u %d\n",
                    dialogue.m_From, dialogue.m_Conversation, dialogue.m_Page, dialogue.m_Reveal);
            PollFd poll {fd, PollOut, 0};
            if (s_Api.m_Poll(&poll, 1, 0) == 1 && (poll.m_Revents & PollOut) != 0 &&
                s_Api.m_Send(fd, data, static_cast<std::size_t>(length), 0) == length) {
                lastSent = dialogue.m_At;
                if (dialogue.m_From > 0)
                    sentTrack = dialogue.m_PeerTrack;
                return;
            }
            s_Api.m_Close(fd);  // Connexion partielle : le panneau ecarte la ligne non terminee.
            fd = -1;
            retryAt = now + 2000;
        }

        void SendDesktopHud() {
            const auto port = coop::config::g_DesktopHudPort.load(std::memory_order_relaxed);
            if (port == 0)
                return;
            const auto now = coop::clock::NowMs();
            SendDesktopDialogue(port, now);
            static int fd = -1;
            static std::uint64_t lastSent = 0, retryAt = 0;
            coop::status::HudSample sample;
            if (now < retryAt || !coop::status::g_Hud.TryLoad(sample) || sample.m_TimeMs <= lastSent)
                return;
            if (fd < 0 && (fd = ConnectDesktop(port, SockDgram)) < 0) {
                retryAt = now + 2000;
                return;
            }
            char packet[96];
            const int size = sample.m_Visible
                ? std::snprintf(packet, sizeof(packet), "HUD1 %d %d %d %d %d %d", sample.m_Peer,
                    sample.m_Life, sample.m_MaxLife, sample.m_Meters, sample.m_Direction, sample.m_Revived)
                : std::snprintf(packet, sizeof(packet), "HUD1 HIDE");
            if (s_Api.m_Send(fd, packet, static_cast<std::size_t>(size), 0) == size)
                lastSent = sample.m_TimeMs;
            else {
                s_Api.m_Close(fd);
                fd = -1;
                retryAt = now + 2000;
            }
            if (fd >= 0 && sample.m_Visible && sample.m_Peer > 0) {
                char name[224];
                coop::players::Info peer;
                coop::players::g_Table.Find(sample.m_Peer, peer);
                const int length = std::snprintf(name, sizeof(name), "HUDNAME %d %s", sample.m_Peer, peer.m_Nick[0] != '\0' ? peer.m_Nick : "-");
                s_Api.m_Send(fd, name, static_cast<std::size_t>(length), 0);
            }
        }

        /* Envoie tout le tampon, par blocs ; false a la premiere erreur. */
        bool SendAll(int fd, const void* data, std::size_t size) {
            const auto* p = static_cast<const std::uint8_t*>(data);
            std::size_t done = 0;
            while (done < size) {
                const std::size_t chunk = (size - done) < 0x8000 ? (size - done) : 0x8000;
                const long n = s_Api.m_Send(fd, p + done, chunk, 0);
                if (n <= 0) {
                    Logging.Log("[botw-coop] net: Send mislukt op 0x%lx/0x%lx (ret %ld, errno %d)",
                        done, size, n, s_Api.m_GetLastErrno());
                    return false;
                }
                done += static_cast<std::size_t>(n);
            }
            return true;
        }

        /* ---- Liaison avec le relais ---- */

        int           s_Fd = -1;
        std::uint32_t s_GearNumber = 0;       /* laatste EARM : wapens voor het volgende ESPN-bericht met dit nummer */
        coop::game::EnemyGear s_Gear;
        std::uint32_t s_ConnectFailures = 0;
        /* 16 Ko : tout ce que le relais envoie en un tick tient en un seul recv. Chaque appel
           systeme coute ~15 ms sous Ryujinx ; avec 512 octets il en fallait une dizaine par tick. */
        char          s_Rx[16384];
        constexpr std::size_t MaxLineLen = 1024;
        std::size_t   s_RxLen = 0;
        /* Debut d'une ligne trop longue jete : le reste, jusqu'a la fin de ligne, l'est aussi (sinon il serait
           lu comme une ligne a part, par exemple "DENY" ; audit Codex 2026-11-16). */
        bool          s_RxSkip = false;
        std::uint64_t s_Sent = 0;

        /* Relais d'une autre version : on ne retente qu'apres ce delai, sans bandeau. */
        constexpr std::uint64_t RefusedRetryMs = 60000;
        constexpr std::uint64_t FullRetryMs = 15000;
        std::uint64_t s_RefusedUntilMs = 0;
        bool          s_RefusedShown = false;
        bool          s_DeniedShown = false;
        bool          s_FullShown = false;   /* server vol gemeld ; blijft tot we echt binnen zijn (RULE FF) */
        bool          s_LifeCap = false;     /* CAP LIFE 1 : LIFE mag ook het leven voor de klap noemen (life_rules.hpp) */
        bool          s_FireCap = false;     /* CAP FIRE 1 : deze server kent vuur in WPN ; een oudere gooit de regel weg */
        coop::pvp::Hit s_HitExtra;            /* laatste PVPE, tot de PVP van dezelfde speler */
        bool          s_ToCap = false;       /* CAP TO 1 : drie spelers of meer, persoonlijke berichten met ontvanger */

        /* Entre dans la session (WELCOME du relais, protocole v4) : avant, on n'envoie que VER et AUTH. */
        bool s_Joined = false;
        bool s_ProfileSent = false;
        /* Le relais tient un journal des transferts (CAP TXN apres PROF) : rapports de points envoyes. */
        bool s_LedgerCap = false;
        bool s_DialogueReadCap = false;
        bool s_RosterCap = false;         /* CAP ROST 1 : de relay noemt elke speler met zijn nummer (SEAT, SPOT) */
        std::uint64_t s_ConnectedAt = 0;  /* "verbonden" nog te melden, zodra ons nummer bekend is */
        bool s_PoseTimeCap = false; /* CAP PT 1 : tijd van elke pose mee (interp.hpp, Stamp) */
        bool s_AnimCap = false; /* CAP ANIM 1 : namen van animaties die de pop mist (anim_state.hpp, NextMissing) */
        std::uint32_t s_KorokTold[coop::korok_reset::KindCount] = {}; /* kenmerk dat over deze verbinding al gemeld is (KRSD, OLFD) */

        bool Live() { return s_Fd >= 0 && s_Joined; }
        void Disconnect(const char* why, bool quiet = false);

        /* Wachtrij vol (het spel haperde te lang) : de relay bewaart dit, dus vraag alles nog een keer. */
        void LostLine(const char* kind) {
            if (!coop::flags::g_StateRequested.exchange(true))
                Logging.Log("[botw-coop] net: %s paste niet in de wachtrij, stand opnieuw gevraagd", kind);
        }

        /*
         * Regels die maar een keer komen en die de relay onthoudt (QRWD, TREE, ODEL). Valt de verbinding weg, dan kwam de laatste
         * misschien niet aan, ook al lukte het verzenden : na het herverbinden gaan ze nog een keer. De relay herkent een dubbele.
         */
        struct Kept {
            char m_Line[128] = {};
            std::uint64_t m_Ms = 0;
            std::uint32_t m_Connection = 0;
            bool m_Field = false;      /* de relay bewaart het bij de kaart van nu : alleen in de open wereld */
        };
        Kept s_Kept[24];
        int s_NextKept = 0;
        std::uint32_t s_Connection = 0, s_KeptConnection = 0;
        constexpr std::uint64_t KeptMs = 120000;

        void SendKept(const char* line, bool field) {
            Kept& kept = s_Kept[s_NextKept];
            s_NextKept = (s_NextKept + 1) % static_cast<int>(std::size(s_Kept));
            std::snprintf(kept.m_Line, sizeof(kept.m_Line), "%s", line);
            kept.m_Ms = coop::clock::NowMs();
            kept.m_Connection = s_Connection;
            kept.m_Field = field;
            if (!SendAll(s_Fd, line, std::strlen(line)))
                Disconnect("echec d'envoi");
        }

        /* Staat weer (REGR) : na opnieuw verbinden niet alsnog als omgehakt of kapot melden. */
        void ForgetKept(std::uint32_t hash) {
            for (Kept& kept : s_Kept) {
                std::uint32_t h = 0;
                if ((std::sscanf(kept.m_Line, "TREE %x", &h) == 1 || std::sscanf(kept.m_Line, "ODEL %x", &h) == 1) && h == hash)
                    kept = Kept {};
            }
        }

        void ResendKept(bool field) {
            if (s_KeptConnection == s_Connection)
                return;
            s_KeptConnection = s_Connection;
            int count = 0;
            for (Kept& kept : s_Kept) {
                if (kept.m_Ms == 0 || kept.m_Connection == s_Connection || coop::clock::NowMs() - kept.m_Ms > KeptMs
                        || (kept.m_Field && !field))
                    continue;
                if (!SendAll(s_Fd, kept.m_Line, std::strlen(kept.m_Line))) {
                    Disconnect("echec d'envoi");
                    return;
                }
                kept.m_Connection = s_Connection;
                count++;
            }
            if (count > 0)
                Logging.Log("[botw-coop] net: %d regels van voor het verbreken nog een keer gestuurd", count);
        }

        /* Achter een bericht voor een speler : " <nummer>", of niets zolang er maar twee spelers zijn. */
        struct Receiver { char c[8]; };
        Receiver To(int id) {
            Receiver r {};
            if (s_ToCap && id > 0 && id < 100000)
                std::snprintf(r.c, sizeof(r.c), " %d", id);
            return r;
        }

        void Disconnect(const char* why, bool quiet) {
            if (s_Fd < 0)
                return;
            s_Api.m_Close(s_Fd);
            s_Fd = -1;
            s_Joined = false;
            coop::host_wait::g_Connected.store(false, std::memory_order_release);
            s_ProfileSent = false;
            s_LedgerCap = false;
            s_DialogueReadCap = false;
            s_AnimCap = false;
            s_PoseTimeCap = false;
            std::memset(s_KorokTold, 0, sizeof(s_KorokTold));
            s_ToCap = false;
            s_LifeCap = false;
            coop::switch_ai::g_PulseCap.store(false, std::memory_order_relaxed);
            coop::rune_share::g_SumCap.store(false, std::memory_order_relaxed);
            coop::moon_sync::g_Cap.store(false, std::memory_order_release);
            coop::sky_sync::g_Cap.store(false, std::memory_order_release);
            coop::sky_sync::g_Near.store(-1, std::memory_order_release);
            s_FireCap = false;
            coop::mail::OnDisconnect();
            coop::transfers::OnDisconnect();
            coop::encounters::OnDisconnect();
            coop::rupees::OnDisconnected();
            coop::worlds::OnConnection(false);
            coop::vehicle::g_Remote.Store(coop::vehicle::Pose {});
            coop::vehicle::g_RemoteParked.Store(coop::vehicle::Parked {});
            coop::horse::ForgetRemote();
#if defined(COOP_TEST_RUTA) && defined(COOP_REMOTE_PAD)
            coop::ruta_telemetry::g_Enabled.store(false, std::memory_order_relaxed);
#endif
            s_RxLen = 0;
            s_RxSkip = false;
            coop::session::g_Remote.SetInactive();
            coop::pvp::g_FriendlyFire.store(false, std::memory_order_relaxed);
            coop::players::g_Table.Clear();
            coop::players::g_Rows.Clear();
            coop::pops::Clear();
            for (coop::tpa::Wire w; coop::tpa::g_Outgoing.Pop(w);) {
            } /* nooit meer verzonden na een herverbinding */
            s_RosterCap = false;
            s_ConnectedAt = 0;
            coop::status::g_RemoteLifeFrom.store(0);
            coop::revive::OnPartnerGone(0);
            coop::status::g_RemoteRevivedAt.store(0);
            coop::champion_fx::ClearRemote();
            Logging.Log("[botw-coop] net: verbinding gesloten (%s), automatisch opnieuw verbinden", why);
            if (!quiet)
                coop::notify::Post(Tr("Coop: verbinding kwijt, opnieuw...", "Coop: connection lost, retrying..."));
        }

        /* Een oudere relay geeft geen nummers : dan na even wachten zonder. */
        void PostConnected(std::uint64_t now) {
            const int own = coop::players::g_Table.Own();
            if (s_ConnectedAt == 0 || (own == 0 && now - s_ConnectedAt < 3000))
                return;
            s_ConnectedAt = 0;
            char msg[64];
            if (own > 0)
                std::snprintf(msg, sizeof(msg), Tr("Coop: verbonden, jij bent P%d (%s)", "Coop: connected, you are P%d (%s)"), own,
                    coop::players::ColorName(own, coop::config::g_English));
            else
                std::snprintf(msg, sizeof(msg), Tr("Coop: verbonden (speler %d)", "Coop: connected (player %d)"), coop::session::g_LocalId.load());
            coop::notify::Post(msg);
        }

        /* Elke andere speler, ook wie niet onze maat is. */
        void PostSeen(int id, bool joined) {
            char msg[64];
            std::snprintf(msg, sizeof(msg), joined ? Tr("%s doet mee", "%s joined") : Tr("%s is weg", "%s left"), Name(id).c);
            coop::notify::Post(msg);
        }

        /* Versions differentes entre ce plugin et le relais : on coupe, un seul bandeau. */
        void RefuseVersion(int relayVersion) {
            Logging.Log("[botw-coop] net: relayversie %d, de onze %d : verbinding geweigerd, nieuwe poging over %u s",
                relayVersion, coop::protocol::Version, static_cast<unsigned>(RefusedRetryMs / 1000));
            if (!s_RefusedShown) {
                char msg[96];
                if (relayVersion > 0)
                    std::snprintf(msg, sizeof(msg), Tr("Coop: andere versie (server %d, mod %d)", "Coop: version mismatch (server %d, mod %d)"), relayVersion, coop::protocol::Version);
                else
                    std::snprintf(msg, sizeof(msg), Tr("Coop: server is te oud (mod %d)", "Coop: server too old (mod %d)"), coop::protocol::Version);
                coop::notify::Post(msg);
                s_RefusedShown = true;
            }
            s_RefusedUntilMs = coop::clock::NowMs() + RefusedRetryMs;
            Disconnect("version differente", true);
        }

        /*
         * Lezen zonder wachten. Poll zonder gegevens slaapt in Ryujinx altijd 50 ms ; RecvFrom met DONTWAIT niet.
         * Negeert een versie die vlag, dan zou de aanroep blijven hangen : ProbeFastRecv test dat na elke
         * verbinding en anders gaat alles via Poll zoals vroeger.
         */
        constexpr int MsgDontWait = 0x80;
        constexpr int RecvTimeoutMs = 600;            /* noodrem als de vlag genegeerd wordt */
        constexpr std::uint64_t RecvBlockedMs = 300;  /* langer dan dit : gewacht in plaats van meteen terug */
        bool s_FastRecv = false;      /* bewezen voor deze verbinding */
        bool s_FastRecvBad = false;   /* de vlag werkt hier niet : tot de herstart alleen Poll */
        int  s_SlowEmpty = 0;
        std::uint64_t s_RecvCalls = 0, s_RecvUs = 0, s_RecvMaxUs = 0;

        std::uint64_t CountReceive(std::uint64_t startUs) {
            const std::uint64_t us = coop::clock::NowUs() - startUs;
            s_RecvCalls++;
            s_RecvUs += us;
            if (us > s_RecvMaxUs)
                s_RecvMaxUs = us;
            return us;
        }

        /* EAGAIN : 11 (Linux, zo geeft Ryujinx het door) of 35 (BSD). */
        bool WouldBlock(int err) { return err == 11 || err == 35; }

        long RecvNoWait(void* buf, std::size_t len) {
            /* Echt adresblok meegeven : zonder meldt Ryujinx 1.4 ENOMEM en is de gelezen tekst weg. */
            alignas(8) std::uint8_t from[32] = {};
            std::uint32_t fromLen = sizeof(SockAddrIn);
            return s_Api.m_RecvFrom(s_Fd, buf, len, MsgDontWait, from, &fromLen);
        }

        /*
         * Direct na het verbinden, voor VER : de relay stuurt dan alleen HELLO en wacht op ons. Na HELLO is er dus
         * zeker niets te lezen. Meteen EAGAIN = de vlag werkt. Een aanroep die toch wacht eindigt door de
         * ontvangst-timeout of doordat de relay een stille verbinding sluit.
         */
        void ProbeFastRecv() {
            s_FastRecv = false;
            s_SlowEmpty = 0;
            if (s_FastRecvBad || s_Api.m_RecvFrom == nullptr) {
                Logging.Log("[botw-coop] net: ontvangst via poll (%s)", s_FastRecvBad ? "eerdere proef mislukt" : "RecvFrom ontbreekt");
                return;
            }
            int slow = 0;
            for (int i = 0; i < 6 && s_RxLen + 1 < sizeof(s_Rx); i++) {
                const std::uint64_t t0 = coop::clock::NowMs();
                const long got = RecvNoWait(s_Rx + s_RxLen, sizeof(s_Rx) - 1 - s_RxLen);
                const int err = got < 0 ? s_Api.m_GetLastErrno() : 0;
                const std::uint64_t ms = coop::clock::NowMs() - t0;
                if (got > 0) {
                    s_RxLen += static_cast<std::size_t>(got); /* HELLO : straks gewoon verwerkt */
                    continue;
                }
                if (got < 0 && WouldBlock(err) && ms < RecvBlockedMs) {
                    s_FastRecv = true;
                    Logging.Log("[botw-coop] net: snelle ontvangst werkt (lege aanroep %lu ms, errno %d)", ms, err);
                    return;
                }
                if (got < 0 && WouldBlock(err) && ++slow < 3)
                    continue; /* een haperende pc is nog geen bewijs */
                if (got == 0 && ms < RecvBlockedMs) {
                    Disconnect("relay sloot de verbinding");
                    return;
                }
                s_FastRecvBad = true;
                Logging.Log("[botw-coop] net: snelle ontvangst werkt niet (ret %ld, errno %d, %lu ms), terug naar poll", got, err, ms);
                if (ms >= RecvBlockedMs)
                    Disconnect("proef snelle ontvangst", true); /* na een timeout is de socket niet meer te vertrouwen */
                return;
            }
            Logging.Log("[botw-coop] net: snelle ontvangst niet bewezen, deze verbinding via poll");
        }

        void TryConnect() {
            const int fd = s_Api.m_Socket(AfInet, SockStream, 0);
            if (fd < 0) {
                Logging.Log("[botw-coop] net: Socket -> %d (errno %d)", fd, s_Api.m_GetLastErrno());
                return;
            }

            SockAddrIn addr {};
            addr.m_Len = sizeof(addr);
            addr.m_Family = AfInet;
            addr.m_PortBe[0] = static_cast<std::uint8_t>(HostPort >> 8);
            addr.m_PortBe[1] = static_cast<std::uint8_t>(HostPort & 0xff);
            std::memcpy(addr.m_Addr, HostIp, 4);

            if (s_Api.m_Connect(fd, &addr, sizeof(addr)) < 0) {
                /* On ne journalise qu'un echec sur 20 pour ne pas noyer le log. */
                if (s_ConnectFailures % 20 == 0) {
                    Logging.Log("[botw-coop] net: relay %u.%u.%u.%u:%u onbereikbaar (errno %d), poging nr.%u, elke 3 s opnieuw proberen",
                        HostIp[0], HostIp[1], HostIp[2], HostIp[3], HostPort, s_Api.m_GetLastErrno(), s_ConnectFailures + 1);
                }
                s_ConnectFailures++;
                s_Api.m_Close(fd);
                return;
            }

            if (s_Api.m_SetSockOpt != nullptr) {
                constexpr int IpProtoTcp = 6, TcpNoDelay = 1;
                const int one = 1;
                const int r = s_Api.m_SetSockOpt(fd, IpProtoTcp, TcpNoDelay, &one, sizeof(one));
                Logging.Log("[botw-coop] net: TCP_NODELAY -> %d%s", r, r == 0 ? "" : " (Nagle blijft actief)");
            }
            if (s_Api.m_SetSockOpt != nullptr) {
                /* struct timeval ; Ryujinx leest alleen het eerste getal en neemt dat als milliseconden. */
                constexpr int SolSocket = 0xffff, SoRcvTimeo = 0x1006;
                const std::int64_t timeout[2] = { RecvTimeoutMs, 0 };
                const int r = s_Api.m_SetSockOpt(fd, SolSocket, SoRcvTimeo, timeout, sizeof(timeout));
                if (r != 0)
                    Logging.Log("[botw-coop] net: ontvangst-timeout -> %d (errno %d)", r, s_Api.m_GetLastErrno());
            }
            Logging.Log("[botw-coop] net: verbonden met de relay %u.%u.%u.%u:%u (na %u mislukking(en))",
                HostIp[0], HostIp[1], HostIp[2], HostIp[3], HostPort, s_ConnectFailures);
            s_ConnectFailures = 0;
            s_Fd = fd;
            ProbeFastRecv();
            if (s_Fd < 0)
                return;

            /* Premiere ligne : notre version du protocole (le relais refuse une autre version). */
            char ver[24];
            const int verLen = std::snprintf(ver, sizeof(ver), "VER %d\n", coop::protocol::Version);
            if (!SendAll(s_Fd, ver, static_cast<std::size_t>(verLen)))
                Disconnect("echec d'envoi");
        }

        int s_LastRemoteId = 0;

        /* Une ligne recue du relais (voir tools/relay.py pour le protocole). */
        using coop::pop_lines::IsStageKey;
        using coop::pop_lines::SaneMtx;
        using coop::pop_lines::ScopeFromPeer;

        /* Voor wat bij de wereld hoort en niet bij zijn lijf : met drie of vier spelers van iedereen in onze scene. */
        const auto ScopeFromAny = [](int from, const char* receivedStage) {
            coop::players::Info info;
            if (!coop::players::Many() || !coop::players::g_Table.Find(from, info))
                return ScopeFromPeer(from, receivedStage);
            const auto stage = coop::game::ReadLoadedStage();
            if (receivedStage != nullptr && std::strcmp(stage.m_Key, receivedStage) != 0)
                return coop::session::SpatialScope {};
            return coop::players::WorldScope(stage);
        };

        /* Bommen, ijs en kampvuur : de rij van deze speler (player_rows.hpp) en de scene waarin het geldt ; -1 : niet voor nu. */
        const auto RowFrom = [](int from, const char* receivedStage, coop::session::SpatialScope& scope) {
            const bool many = coop::players::Many();
            const auto stage = coop::game::ReadLoadedStage();
            if (std::strcmp(stage.m_Key, receivedStage) != 0 || (!many && from != coop::session::g_Remote.Id()))
                return -1;
            const int row = coop::players::g_Rows.Of(from, many, coop::players::g_Table);
            if (row < 0)
                return -1;
            scope = coop::players::RowScope(row, stage);
            return scope.m_PeerTrack != 0 ? row : -1;
        };

        std::uint64_t RevisionFromSpatialMessage(const char* receivedStage) {
            const auto stage = coop::game::ReadLoadedStage();
            // Les anciens relais v7 n'ajoutent pas la carte aux messages d'ennemi.
            if (*receivedStage == '\0' || std::strcmp(stage.m_Key, receivedStage) == 0)
                return stage.m_Revision;
            return 0;
        }

        bool SaneSum(const coop::rune_share::Sum& p) {
            for (int i = 0; i < 3; i++)
                if (!std::isfinite(p.m_Impulse[i]) || std::fabs(p.m_Impulse[i]) > 1.0e6f || !std::isfinite(p.m_Point[i])
                    || std::fabs(p.m_Point[i]) > 20000.0f)
                    return false;
            return p.m_Hash != 0 && p.m_Hits < 256;
        }

        bool SaneImpulse(const coop::rune_share::Impulse& p) {
            for (int i = 0; i < 3; i++)
                if (!std::isfinite(p.m_Impulse[i]) || std::fabs(p.m_Impulse[i]) > 1.0e6f || !std::isfinite(p.m_Point[i])
                    || std::fabs(p.m_Point[i]) > 20000.0f)
                    return false;
            return p.m_Args[3] >= -1 && p.m_Args[3] < 256; /* -1 : geen wapensoort (pijl, steen) */
        }

        bool SaneArrow(const coop::arrows::Msg& a) {
            using namespace coop::arrow_rules;
            for (int i = 0; i < 3; i++)
                if (!std::isfinite(a.m_Pos[i]) || std::fabs(a.m_Pos[i]) > 20000.0f || !std::isfinite(a.m_Velocity[i])
                    || std::fabs(a.m_Velocity[i]) > MaxSpeed)
                    return false;
            return a.m_Phase < PhaseCount && a.m_Kind < KindCount && a.m_Number != 0 && a.m_Number <= (a.m_Phase == Ready ? MaxVolley : 65535u);
        }

        void HandleLine(const char* line) {
            /* Rencontres communes (ENCON, ENCOFF, ENCD) : traitees sur le fil du jeu (encounters.cpp). */
            if (coop::encounters::OnLine(line))
                return;
            /* Gedeelde rupees (rupees.hpp) : RUPT, verwerkt op de speldraad. */
            if (coop::worlds::OnLine(line))
                return;
            if (coop::rupees::OnLine(line))
                return;
            /* Een speler die niet onze maat is maar wel in beeld kan staan (pops.hpp). */
            if (std::strncmp(line, "POP ", 4) == 0) {
                if (Live())
                    coop::pops::Receive(line + 4);
                return;
            }
            coop::pops::Direct(line);
            if (coop::pop_lines::ReceiveSentAt(line))
                return;
            int id = 0;
            int m_days = 0, m_weather = 0;
            int dropStageAt = 0;
            int enemyStageAt = 0;
            [[maybe_unused]] int m_lx = 0, m_ly = 0, m_ms = 0;
            if (std::strncmp(line, "MTX ", 4) == 0) {
                coop::pop_lines::Place p;
                if (!Live() || !coop::pop_lines::ReadPlace(line, p))
                    return;
                id = p.m_Id;
                if (id != s_LastRemoteId) {
                    coop::champion_fx::ClearRemote();
                    coop::anim_state::ResetRemoteHold();
                }
                s_LastRemoteId = id;
                const auto now = coop::clock::NowMs();
                const float position[3] = { p.m_Mtx[3], p.m_Mtx[7], p.m_Mtx[11] };
                coop::players::g_Table.SetSpot(id, position, p.m_Mtx[2], p.m_Mtx[10], p.m_Stage, now);
                const bool first = coop::players::g_Table.FirstSeen(id);
                if (s_RosterCap ? first : !coop::session::g_Remote.IsActive())
                    PostSeen(id, true);
                coop::pop_lines::SetPlace(p, now);
            } else if (std::strncmp(line, "SPOT ", 5) == 0) {
                /* Een speler die niet onze maat is : alleen zijn plek en leven. */
                float pos[3], fx = 0.0f, fz = 0.0f;
                int life = 0, max = 0, end = 0;
                char stage[64] = {};
                if (!Live() || std::sscanf(line, "SPOT %d %f %f %f %f %f %d %d %63s%n", &id, &pos[0], &pos[1], &pos[2], &fx, &fz, &life, &max,
                        stage, &end) != 9 || line[end] != '\0' || id <= 0 || id == coop::session::g_LocalId || !IsStageKey(stage))
                    return;
                bool sane = std::isfinite(fx) && std::isfinite(fz);
                for (const float v : pos)
                    sane = sane && std::isfinite(v) && std::fabs(v) < 100000.0f;
                if (!sane)
                    return;
                const auto now = coop::clock::NowMs();
                coop::players::g_Table.SetSpot(id, pos, fx, fz, stage, now);
                if (life >= 0 && max > 0 && max <= 1000 && life <= max + 1000)
                    coop::players::g_Table.SetLife(id, life, max, now);
                if (coop::players::g_Table.FirstSeen(id))
                    PostSeen(id, true);
            } else if (std::strncmp(line, "SEAT ", 5) == 0) {
                char nick[coop::players::NickHex + 1] = {};
                int number = 0, end = 0;
                if (!Live() || std::sscanf(line, "SEAT %d %d %192s%n", &id, &number, nick, &end) != 3 || line[end] != '\0' || id <= 0
                        || number < 0 || number > 99 || (std::strcmp(nick, "-") != 0 && !coop::config::IsNicknameHex(nick)))
                    return;
                if (id == coop::session::g_LocalId) {
                    if (number > 0 && number != coop::players::g_Table.Own())
                        Logging.Log("[botw-coop] net: wij zijn P%d (J%d)", number, id);
                    coop::players::g_Table.SetOwn(number);
                    return;
                }
                if (number == 0) {
                    if (coop::players::g_Table.Seen(id))
                        PostSeen(id, false);
                    coop::players::g_Table.Gone(id);
                    coop::pops::Gone(id);
                    g_Byes[id & 15].fetch_add(1); /* wie niet onze maat was, gaf geen BYE */
                    return;
                }
                if (coop::players::g_Table.Seat(id, number, std::strcmp(nick, "-") != 0 ? nick : "", coop::clock::NowMs()))
                    Logging.Log("[botw-coop] net: J%d is P%d, %d andere speler(s) in de sessie", id, number, coop::players::g_Table.Count());
            } else if (int hpLife = 0, hpMax = 0; std::sscanf(line, "HP %d %d %d", &id, &hpLife, &hpMax) == 3) {
                /* Bornes (quarts de coeur ; borne choisie, bien au-dessus du jeu) : status.cpp calcule
                   max * 2 / 5, qui debordait avec un maximum enorme (audit Codex 2026-11-16). */
                if (hpLife < 0 || hpMax <= 0 || hpMax > 1000 || hpLife > hpMax + 1000)
                    return;
                coop::status::g_RemoteLife.store(hpLife);
                coop::status::g_RemoteMax.store(hpMax);
                /* Tijd en afzender altijd : ook de levensbalk in het spel (partner_ui.cpp) wil verse harten. */
                coop::status::g_RemoteLifeAt.store(coop::clock::NowMs());
                coop::status::g_RemoteLifeFrom.store(id);
                coop::players::g_Table.SetLife(id, hpLife, hpMax, coop::clock::NowMs());
            } else if (coop::weapons::Gift gift; std::sscanf(line, "GIFT %d %47s %d %x %d", &id, gift.m_Name, &gift.m_Value,
                           &gift.m_BonusFlags, &gift.m_BonusValue) >= 3) {
                /* Oud bericht (niet meer verstuurd sinds 5.95) : zette zonder vragen iets in de inventaris. Geven gaat nu
                   met toestemming via GIVE, dus dit wordt genegeerd (beveiligingsreview 21-12-2026). */
                static int s_GiftLogs = 0;
                if (s_GiftLogs++ < 3)
                    Logging.Log("[botw-coop] oud cadeaubericht van J%d genegeerd", id);
            } else if (coop::weapons::Gift drop; (std::strncmp(line, "GDRP ", 5) == 0 || std::strncmp(line, "GDRX ", 5) == 0)
                       && std::sscanf(line + 5, "%d %x %47s %f %f %f %d %x %d %n", &id, &drop.m_DropId, drop.m_Name,
                           &drop.m_Pos[0], &drop.m_Pos[1], &drop.m_Pos[2], &drop.m_Value, &drop.m_BonusFlags, &drop.m_BonusValue,
                           &dropStageAt) >= 7) {
                /* 8e et 9e valeurs facultatives : bonus de l'arme (bits hexadecimaux, valeur), pose sur l'objet
                   quand on ramasse la copie (NOTES 5.96). */
                /* Objet lache au sol par le partenaire : recree au meme endroit dans le fil du jeu. Noms
                   Weapon_* et Item_* seulement, position finie et bornee (la carte fait ~12 km). */
                drop.m_Kind = coop::weapons::Gift::Kind::Drop;
                drop.m_Quiet = line[3] == 'X';
                if (dropStageAt != 0)
                    dropStageAt += 5;
                drop.m_From = drop.m_Owner = id;
                const bool named = std::strncmp(drop.m_Name, "Weapon_", 7) == 0 || std::strncmp(drop.m_Name, "Item_", 5) == 0;
                bool sane = true;
                for (const float v : drop.m_Pos)
                    sane = sane && std::isfinite(v) && std::fabs(v) < 20000.0f;
                const auto stage = coop::game::ReadLoadedStage();
                // Les anciens relais transmettent GDRP sans carte. Leur dernière pose sert de référence.
                if (ScopeFromAny(id, nullptr).m_PeerTrack != 0 && (dropStageAt == 0 || line[dropStageAt] == '\0'
                        || std::strcmp(line + dropStageAt, stage.m_Key) == 0))
                    drop.m_DropScope = coop::players::WorldScope(stage);
                if (named && sane && drop.m_Value > 0 && drop.m_Value < 1000000 && drop.m_DropScope.m_StageRevision != 0)
                    coop::weapons::g_GiftIn.Push(drop);
            } else if (coop::weapons::Gift pick; std::sscanf(line, "GPCK %d %x %d %d", &id, &pick.m_DropId, &pick.m_Owner, &pick.m_Reason) >= 3) {
                /* Le partenaire a ramasse un objet partage au sol : notre copie est retiree (fil du jeu). */
                pick.m_Kind = coop::weapons::Gift::Kind::Pick;
                pick.m_From = id;
                coop::weapons::g_GiftIn.Push(pick);
            } else if (int meal = 0; std::sscanf(line, "MEAL %d %d", &id, &meal) == 2) {
                /* Repas du partenaire : soin applique dans le fil du jeu (status.cpp), 30 cœurs au plus. */
                if (coop::config::g_Meal && meal > 0 && meal <= 120) {
                    coop::status::g_MealFrom.store(id);
                    coop::status::g_PendingMealIn.fetch_add(meal);
                }
                if (!coop::players::Many() || id == coop::session::g_Remote.Id())
                    coop::anim_state::NoteRemoteAction(coop::anim_state::ActEat); /* de partner eet */
            } else if (int savedDist = 0; std::sscanf(line, "SAVED %d %d", &id, &savedDist) == 2) {
                /* Le partenaire vient d'etre releve grace a nous (revive.cpp). */
                if (coop::config::g_DesktopHudPort.load(std::memory_order_relaxed) != 0 && id == coop::session::g_Remote.Id())
                    coop::status::g_RemoteRevivedAt.store(coop::clock::NowMs());
                char msg[64];
                std::snprintf(msg, sizeof(msg), Tr("Je hebt %s gered!", "You saved %s!"), Name(id).c);
                coop::notify::Post(msg);
                coop::revive::OnSaved();
                coop::gesture::Request(coop::gesture::Kind::HandOver);
                Logging.Log("[botw-coop] redding : speler %d is dankzij ons overeind geholpen (%d m)", id, savedDist);
            } else if (coop::pop_lines::Receive(line, Live())) {
            } else if (std::strncmp(line, "BOMB ", 5) == 0) {
                /* Bombe de la tablette du partenaire : emplacement (0 ronde, 1 cube), type (0 aucune), matrice monde
                   3x4 (bombs.hpp). Position bornee comme GDRP (la carte fait ~12 km). */
                int slot = -1;
                int row = -1;
                unsigned kind = 0, serial = 0, exploded = 0;
                coop::bombs::State b;
                float* o = b.m_Mtx;
                char sourceStage[64];
                int end = 0;
                if (std::sscanf(line, "BOMB %d %d %u %u %f %f %f %f %f %f %f %f %f %f %f %f %u %63s %n",
                        &id, &slot, &kind, &serial, &o[0], &o[1], &o[2], &o[3], &o[4], &o[5], &o[6], &o[7],
                        &o[8], &o[9], &o[10], &o[11], &exploded, sourceStage, &end) == 18 && line[end] == '\0'
                    && Live() && slot >= 0 && slot < coop::bombs::Slots && kind < static_cast<unsigned>(coop::bombs::KindCount)
                    && exploded <= 1 && SaneMtx(o, 20000.0f)
                    && (row = RowFrom(id, sourceStage, b.m_Scope)) >= 0) {
                    b.m_Kind = kind;
                    b.m_Serial = serial;
                    b.m_Exploded = exploded == 1 ? 1u : 0u; /* aussi type non nul : explosion commencee (NOTES 6.05) */
                    coop::bombs::g_Remote[row * coop::bombs::Slots + slot].Store(b);
                }
            } else if (std::strncmp(line, "ODEL ", 5) == 0) {
                /* Objet de carte detruit chez le partenaire (vanish.hpp, NOTES 6.28) : HashId. */
                coop::vanish::Msg m;
                int keep = 0;
                const int n = std::sscanf(line, "ODEL %d %x %d", &id, &m.m_Hash, &keep);
                m.m_Live = id != 0;
                m.m_Keep = keep == 1 || !m.m_Live;
                if (n >= 2 && (m.m_Hash != 0 || !m.m_Live)) { /* 0 van de relay : lijst leegmaken */
                    m.m_Frame = coop::vanish::g_GameFrame.load(std::memory_order_relaxed); /* date de reception (relecture Codex) */
                    if (!coop::vanish::g_Incoming.Push(m))
                        LostLine("ODEL");
                }
            } else if (std::strncmp(line, "TREE ", 5) == 0) {
                /* Boom omgehakt bij de partner, of eerder in deze sessie (id 0) : HashId, valrichting (trees.hpp). */
                coop::trees::Msg m;
                if (std::sscanf(line, "TREE %d %x %f %f %f", &id, &m.m_Hash, &m.m_Dir[0], &m.m_Dir[1], &m.m_Dir[2]) == 5
                    && std::isfinite(m.m_Dir[0]) && std::isfinite(m.m_Dir[1]) && std::isfinite(m.m_Dir[2])) {
                    m.m_Live = id != 0;
                    if (!coop::trees::g_Incoming.Push(m))
                        LostLine("TREE");
                }
            } else if (std::strncmp(line, "REGR ", 5) == 0) {
                /* Dit mag er weer staan : boom of kapot voorwerp, dat weet de relay niet voor ons. */
                coop::trees::Msg tree;
                coop::vanish::Msg thing;
                if (std::sscanf(line, "REGR %d %x", &id, &tree.m_Hash) == 2 && tree.m_Hash != 0) {
                    ForgetKept(tree.m_Hash);
                    thing.m_Hash = tree.m_Hash;
                    tree.m_Back = thing.m_Back = true;
                    if (!coop::trees::g_Incoming.Push(tree) || !coop::vanish::g_Incoming.Push(thing))
                        LostLine("REGR");
                }
            } else if (std::strncmp(line, "TRNK ", 5) == 0) {
                /* De stam van deze omgehakte boom is bij de partner kapot. */
                coop::trees::Msg m;
                m.m_Trunk = m.m_Live = true;
                if (std::sscanf(line, "TRNK %d %x", &id, &m.m_Hash) == 2 && m.m_Hash != 0)
                    coop::trees::g_Incoming.Push(m);
            } else if (std::strncmp(line, "TRCH ", 5) == 0 || std::strncmp(line, "TROF ", 5) == 0) {
                /* Allumage TRCH ou extinction TROF d'une torche d'enigme : HashId. */
                coop::torches::Msg m;
                if (std::sscanf(line + 5, "%d %x", &id, &m.m_Hash) == 2 && m.m_Hash != 0) {
                    m.m_Lit = line[2] == 'C';
                    m.m_Stored = id == 0;
                    m.m_Frame = coop::torches::g_GameFrame.load(std::memory_order_relaxed); /* date de reception */
                    if (!coop::torches::g_Incoming.Push(m))
                        LostLine("TRCH");
                }
            } else if (std::strncmp(line, "PULSE ", 6) == 0) {
                /* Tijdschakelaar waar de partner op staat (switch_ai.hpp, PulseHold) : HashId, 1 erop / 0 eraf. */
                coop::switch_ai::Msg m;
                int stageAt = 0;
                if (std::sscanf(line, "PULSE %d %x %u %n", &id, &m.m_Hash, &m.m_On, &stageAt) == 3 && m.m_Hash != 0 && m.m_On <= 1) {
                    m.m_Scope = ScopeFromAny(id, line + stageAt);
                    if (m.m_Scope.m_PeerTrack != 0) {
                        m.m_Frame = coop::switch_ai::g_GameFrame.load(std::memory_order_relaxed);
                        m.m_PulseUs = coop::clock::NowUs();
                        coop::switch_ai::g_Incoming.Push(m);
                    }
                }
            } else if (std::strncmp(line, "SWAI ", 5) == 0) {
                /* Interrupteur a IA On/Off du partenaire (switch_ai.hpp, NOTES 6.35) : HashId, 1 actif / 0 inactif, version. */
                coop::switch_ai::Msg m;
                int stageAt = 0;
                if (std::sscanf(line, "SWAI %d %x %u %u %n", &id, &m.m_Hash, &m.m_On, &m.m_Ver, &stageAt) == 4
                    && m.m_Hash != 0 && m.m_On <= 1 && m.m_Ver != 0
                    && (m.m_Hash != coop::switch_ai::WaterTimerHash ||
                        (id > 0 && static_cast<unsigned>(id) == (m.m_Ver & 0xffu)))) {
                    const char* receivedStage = line + stageAt;
                    m.m_Scope = ScopeFromAny(id, *receivedStage == '\0' ? nullptr : receivedStage);
                    if (m.m_Scope.m_PeerTrack != 0) {
                        m.m_Frame = coop::switch_ai::g_GameFrame.load(std::memory_order_relaxed);
                        coop::switch_ai::g_Incoming.Push(m);
                    }
                }
            } else if (std::strncmp(line, "GYRO ", 5) == 0) {
                /* Plateau gyroscopique incline chez le partenaire (gyro.hpp, NOTES 6.31) : HashId, 9 floats. */
                coop::gyro::Msg m;
                float* r = m.m_Rot;
                if (std::sscanf(line, "GYRO %d %x %f %f %f %f %f %f %f %f %f", &id, &m.m_Hash, &r[0], &r[1], &r[2], &r[3], &r[4], &r[5],
                        &r[6], &r[7], &r[8]) == 11 && m.m_Hash != 0) {
                    m.m_Frame = coop::gyro::g_GameFrame.load(std::memory_order_relaxed); /* date de reception */
                    m.m_From = id;
                    coop::gyro::g_Incoming.Push(m);
                }
            } else if (std::strncmp(line, "MPIN ", 5) == 0 || std::strncmp(line, "MSTP ", 5) == 0) {
                /* Carte partagee (map_share.hpp) : punaise (couleur, posee, x y z, init) ou tampon (0 pose / 1 retire,
                   icone, x y z). Positions bornees comme GDRP (la carte fait ~12 km). */
                coop::map_share::Msg m;
                float* p = m.m_Pos;
                int end = 0;
                const bool pin = line[1] == 'P';
                const bool ok = pin
                    ? std::sscanf(line, "MPIN %d %d %d %f %f %f %d %n", &id, &m.m_A, &m.m_B, &p[0], &p[1], &p[2], &m.m_Init, &end) == 7
                    : std::sscanf(line, "MSTP %d %d %d %f %f %f %n", &id, &m.m_A, &m.m_B, &p[0], &p[1], &p[2], &end) == 6;
                if (ok && line[end] == '\0' && Live() && id > 0 && id != coop::session::g_LocalId
                    && std::isfinite(p[0]) && std::isfinite(p[1]) && std::isfinite(p[2])
                    && std::fabs(p[0]) < 20000.0f && std::fabs(p[1]) < 20000.0f && std::fabs(p[2]) < 20000.0f
                    && (m.m_A == 0 || m.m_A == 1 || (pin && m.m_A >= 0 && m.m_A < 5))) {
                    m.m_Kind = pin ? 0u : 1u;
                    m.m_From = id;
                    if (!coop::map_share::g_Incoming.Push(m))
                        coop::map_share::g_IncomingDropped.fetch_add(1, std::memory_order_relaxed);
                }
            } else if (std::strncmp(line, "PVPE ", 5) == 0) {
                /* Hoort bij de PVP die er meteen achteraan komt (pvp.hpp). */
                int element = 0, level = 0, end = 0;
                s_HitExtra = {};
                if (std::sscanf(line, "PVPE %d %d %d %n", &id, &element, &level, &end) == 3 && line[end] == '\0' && id > 0
                    && element >= 0 && element < coop::pvp::swings::ElementCount && level >= 0 && level <= 2) {
                    s_HitExtra.m_From = id;
                    s_HitExtra.m_Element = element;
                    s_HitExtra.m_Level = level;
                }
            } else if (std::strncmp(line, "PVP ", 4) == 0) {
                /* Coup du partenaire (pvp.hpp) : genre 1..4, attaque en quarts de coeur avant defense. */
                coop::pvp::Hit h;
                int end = 0;
                if (std::sscanf(line, "PVP %d %d %d %n", &id, &h.m_Kind, &h.m_Amount, &end) == 3 && line[end] == '\0' && Live() && id > 0
                    && !coop::minigame_guard::Isolated()   /* in een minigame kan niemand elkaar raken */
                    && id != coop::session::g_LocalId && h.m_Kind >= 1 && h.m_Kind <= 4 && h.m_Amount >= 1 && h.m_Amount <= coop::pvp::MaxAmount) {
                    h.m_From = id;
                    if (s_HitExtra.m_From == id) {
                        h.m_Element = s_HitExtra.m_Element;
                        h.m_Level = s_HitExtra.m_Level;
                    }
                    coop::pvp::g_Incoming.Push(h);
                }
                s_HitExtra = {};
            } else if (std::strncmp(line, "TPH ", 4) == 0) {
                int from = 0, side = 0, state = 0, ms = 0;
                if (std::sscanf(line, "TPH %d %d %d %d", &from, &side, &state, &ms) == 4 && from != coop::session::g_LocalId)
                    coop::tpa::OnReport(from, side, state, ms);
            } else if (std::strncmp(line, "TPQ ", 4) == 0 || std::strncmp(line, "TPR ", 4) == 0) {
                /* Teleportverzoek of antwoord van de partner (tpa.hpp). */
                int value = 0, end = 0;
                const bool request = line[2] == 'Q';
                if (std::sscanf(line + 4, "%d %d %n", &id, &value, &end) == 2 && line[4 + end] == '\0' && Live() && id > 0
                    && id != coop::session::g_LocalId && (request ? (value == 1 || value == 2) : (value == 0 || value == 1))) {
                    Logging.Log("[botw-coop] teleport : %s van J%d binnengekomen (%d)", request ? "vraag" : "antwoord", id, value);
                    if (!coop::tpa::g_Incoming.Push({ request, id, value }))
                        Logging.Log("[botw-coop] teleport : wachtrij vol, bericht van J%d vervalt", id);
                } else {
                    Logging.Log("[botw-coop] teleport : bericht \"%s\" geweigerd (vorm, afzender of nog niet in de sessie)", line);
                }
            } else if (std::strncmp(line, "ARMR ", 5) == 0 || std::strncmp(line, "KITM ", 5) == 0) {
                /* Kledingstuk of sleutelvoorwerp dat de partner kreeg (item_share.hpp) : naam van het acteur. */
                const bool armor = line[0] == 'A';
                coop::item_share::Msg m;
                int end = 0;
                bool valid = std::sscanf(line + 5, "%d %47s %n", &id, m.m_Name, &end) == 2 && line[5 + end] == '\0' && Live() && id > 0
                    && id != coop::session::g_LocalId
                    && (armor ? coop::item_share_rules::IsArmor(m.m_Name) : coop::item_share_rules::SharedKeyItem(m.m_Name));
                for (const char* c = m.m_Name; valid && *c != '\0'; c++)
                    valid = (*c >= 'A' && *c <= 'Z') || (*c >= 'a' && *c <= 'z') || (*c >= '0' && *c <= '9') || *c == '_';
                if (valid) {
                    m.m_From = id;
                    coop::item_share::g_Incoming.Push(m);
                }
            } else if (std::strncmp(line, "QRWD ", 5) == 0) {
                /* Questbeloning van de partner (quest_share.hpp) ; afzender 0 = bewaard door de server. */
                coop::quest_share::Msg m;
                int end = 0;
                bool valid = std::sscanf(line + 5, "%d %x %47s %d %d %d %n", &id, &m.m_Flag, m.m_Name, &m.m_Type, &m.m_Value, &m.m_Count,
                        &end) == 6 && line[5 + end] == '\0' && Live() && id >= 0 && id != coop::session::g_LocalId && m.m_Flag != 0
                    && coop::quest_share_rules::SharedReward(m.m_Name, m.m_Type, m.m_Value, m.m_Count);
                for (const char* c = m.m_Name; valid && *c != '\0'; c++)
                    valid = (*c >= 'A' && *c <= 'Z') || (*c >= 'a' && *c <= 'z') || (*c >= '0' && *c <= '9') || *c == '_';
                if (valid && !coop::quest_share::g_Incoming.Push(m))
                    LostLine("QRWD");
            } else if (std::strncmp(line, "SWST ", 5) == 0) {
                /* Interrupteur au sol du partenaire (switches.hpp, NOTES 6.27) : HashId, 1 enfonce / 0 relache. */
                coop::switches::Msg m;
                if (std::sscanf(line, "SWST %d %x %u", &id, &m.m_Hash, &m.m_Pressed) == 3 && m.m_Hash != 0 && m.m_Pressed <= 1)
                    coop::switches::g_Incoming.Push(m);
            } else if (std::strncmp(line, "HROT ", 5) == 0) {
                coop::beast_rotate::WheelPhase phase;
                char sourceStage[64];
                int end = 0;
                if (std::sscanf(line, "HROT %d %x %f %f %63s %n", &id, &phase.m_Hash, &phase.m_Angle,
                        &phase.m_Velocity, sourceStage, &end) == 5 && line[end] == '\0'
                    && Live() && id > 0 && id < coop::session::g_LocalId && phase.m_Hash != 0
                    && std::fabs(phase.m_Angle) <= coop::beast_rotate::HalfTurn + 0.00001f
                    && std::fabs(phase.m_Velocity) <= coop::beast_rotate::MaxWheelSpeed
                    && (phase.m_Scope = ScopeFromAny(id, sourceStage)).m_PeerTrack != 0) {
                    phase.m_TimeMs = coop::clock::NowMs();
                    phase.m_From = id;
                    coop::beast_rotate::g_WheelIncoming.Push(phase);
                }
            } else if (std::strncmp(line, "ICEX ", 5) == 0) {
                int slot = -1, row = -1;
                coop::ice::Shatter request;
                char sourceStage[64];
                int end = 0;
                if (std::sscanf(line, "ICEX %d %d %d %u %63s %n", &id, &request.m_Owner, &slot, &request.m_Serial,
                        sourceStage, &end) == 5 && line[end] == '\0'
                    && Live() && request.m_Owner == coop::session::g_LocalId && request.m_Serial != 0
                    && slot >= 0 && slot < coop::ice::Slots
                    && (row = RowFrom(id, sourceStage, request.m_Scope)) >= 0) {
                    request.m_TimeMs = coop::clock::NowMs();
                    coop::ice::g_ShatterIncoming[row * coop::ice::Slots + slot].Store(request);
                }
            } else if (std::strncmp(line, "ICE ", 4) == 0) {
                /* Pilier de glace du partenaire (ice.hpp, NOTES 6.25) : emplacement 0..2, numero, present, matrice monde. */
                int slot = -1, row = -1;
                unsigned serial = 0, alive = 0;
                coop::ice::State st;
                float* o = st.m_Mtx;
                char sourceStage[64];
                int end = 0;
                if (std::sscanf(line, "ICE %d %d %u %u %f %f %f %f %f %f %f %f %f %f %f %f %63s %n",
                        &id, &slot, &serial, &alive, &o[0], &o[1], &o[2], &o[3], &o[4], &o[5], &o[6], &o[7],
                        &o[8], &o[9], &o[10], &o[11], sourceStage, &end) == 17 && line[end] == '\0'
                    && Live() && slot >= 0 && slot < coop::ice::Slots && alive <= 1 && SaneMtx(o, 20000.0f)
                    && (row = RowFrom(id, sourceStage, st.m_Scope)) >= 0) {
                    st.m_Serial = serial;
                    st.m_Alive = alive;
                    coop::ice::g_Remote[row * coop::ice::Slots + slot].Store(st);
                }
            } else if (std::strncmp(line, "CAMP ", 5) == 0) {
                /* Zelfgelegd kampvuur van de partner (campfire.hpp). */
                int slot = -1, end = 0, row = -1;
                coop::campfire::Fire f;
                char sourceStage[64];
                if (std::sscanf(line, "CAMP %d %d %u %u %f %f %f %63s %n", &id, &slot, &f.m_Serial, &f.m_State, &f.m_Pos[0],
                        &f.m_Pos[1], &f.m_Pos[2], sourceStage, &end) == 8 && line[end] == '\0'
                    && Live() && slot >= 0 && slot < coop::campfire::Slots && f.m_Serial != 0 && f.m_State <= coop::campfire::State_Burning
                    && std::fabs(f.m_Pos[0]) <= 20000.0f && std::fabs(f.m_Pos[1]) <= 20000.0f && std::fabs(f.m_Pos[2]) <= 20000.0f
                    && (row = RowFrom(id, sourceStage, f.m_Scope)) >= 0)
                    coop::campfire::g_Remote[row * coop::campfire::Slots + slot].Store(f);
            } else if (std::strncmp(line, "CAMX ", 5) == 0) {
                /* De kopie van ons kampvuur ging bij de ander aan of uit (campfire.hpp). */
                int slot = -1, end = 0, row = -1;
                unsigned lit = 0;
                coop::campfire::Ask ask;
                char sourceStage[64];
                if (std::sscanf(line, "CAMX %d %d %d %u %u %63s %n", &id, &ask.m_Owner, &slot, &ask.m_Serial, &lit, sourceStage, &end) == 6
                    && line[end] == '\0' && Live() && ask.m_Owner == coop::session::g_LocalId && ask.m_Serial != 0 && lit <= 1
                    && slot >= 0 && slot < coop::campfire::Slots && (row = RowFrom(id, sourceStage, ask.m_Scope)) >= 0) {
                    ask.m_Lit = lit == 1;
                    ask.m_TimeMs = coop::clock::NowMs();
                    coop::campfire::g_AskIncoming[row * coop::campfire::Slots + slot].Store(ask);
                }
            } else if (std::strncmp(line, "OFIR ", 5) == 0) {
                /* Kist, boom, vijand ... die bij de ander brandt (burning.hpp). */
                coop::burning::Msg m;
                char sourceStage[64];
                int end = 0;
                if (std::sscanf(line, "OFIR %d %x %d %63s %n", &id, &m.m_Hash, &m.m_Fire, sourceStage, &end) == 4 && line[end] == '\0'
                    && Live() && m.m_Hash != 0 && m.m_Fire >= 0 && m.m_Fire <= 2
                    && (m.m_Scope = ScopeFromAny(id, sourceStage)).m_PeerTrack != 0)
                    coop::burning::g_Incoming.Push(m);
            } else if (std::strncmp(line, "FIRE ", 5) == 0) {
                /* Depart de feu du partenaire (fire.hpp, NOTES 6.24) : type de projectile, position monde bornee comme BOMB. */
                unsigned kind = 0;
                coop::fire::Event e;
                char sourceStage[64];
                int end = 0;
                if (std::sscanf(line, "FIRE %d %u %f %f %f %63s %n", &id, &kind, &e.m_Pos[0], &e.m_Pos[1],
                        &e.m_Pos[2], sourceStage, &end) == 6 && line[end] == '\0'
                    && Live() && kind < coop::fire::KindCount && std::isfinite(e.m_Pos[0]) && std::isfinite(e.m_Pos[1])
                    && std::isfinite(e.m_Pos[2]) && std::fabs(e.m_Pos[0]) < 20000.0f && std::fabs(e.m_Pos[1]) < 20000.0f
                    && std::fabs(e.m_Pos[2]) < 20000.0f
                    && (e.m_Scope = ScopeFromAny(id, sourceStage)).m_PeerTrack != 0) {
                    e.m_Kind = kind;
                    coop::fire::g_Incoming.Push(e);
                }
            } else if (std::strncmp(line, "GRAS ", 5) == 0) {
                /* Gras of een kleine boom, gemaaid door de partner (grass.hpp). */
                coop::grass::Cut c;
                char sourceStage[64];
                int end = 0;
                if (std::sscanf(line, "GRAS %d %d %u %f %f %f %f %f %63s %n", &id, &c.m_Kind, &c.m_Flags, &c.m_Pos[0], &c.m_Pos[1],
                        &c.m_Pos[2], &c.m_Radius, &c.m_Power, sourceStage, &end) == 9 && line[end] == '\0'
                    && Live() && coop::grass::KindShared(c.m_Kind) && c.m_Flags <= coop::grass::Flag_All
                    && std::fabs(c.m_Pos[0]) < 20000.0f && std::fabs(c.m_Pos[1]) < 20000.0f && std::fabs(c.m_Pos[2]) < 20000.0f
                    && c.m_Radius > 0.0f && c.m_Radius <= coop::grass::MaxRadius && c.m_Power > 0.0f && c.m_Power <= coop::grass::MaxPower
                    && (c.m_Scope = ScopeFromAny(id, sourceStage)).m_PeerTrack != 0)
                    coop::grass::g_CutIn.Push(c);
            } else if (std::strncmp(line, "BRND ", 5) == 0) {
                /* Gras dat bij de partner vlam vat (grass.hpp) : tegel en 64 cellen als bits. */
                coop::grass::Burn b;
                char sourceStage[64];
                int end = 0;
                if (std::sscanf(line, "BRND %d %d %d %x %x %63s %n", &id, &b.m_Tile[0], &b.m_Tile[1], &b.m_Bits[0], &b.m_Bits[1],
                        sourceStage, &end) == 6 && line[end] == '\0'
                    && Live() && std::abs(b.m_Tile[0]) <= 2000 && std::abs(b.m_Tile[1]) <= 2000
                    && (b.m_Scope = ScopeFromAny(id, sourceStage)).m_PeerTrack != 0) {
                    b.m_Frame = coop::grass::g_GameFrame.load(std::memory_order_relaxed);
                    coop::grass::g_BurnIn.Push(b);
                }
            } else if (std::strncmp(line, "EARM ", 5) == 0) {
                /* Wapens van de vijand uit het volgende ESPN-bericht (night_enemies.hpp). */
                coop::game::EnemyGear g;
                auto& n = g.m_Items;
                std::uint32_t number = 0;
                char sourceStage[64];
                int end = 0;
                static_assert(coop::game::EnemyGear::Length == 24 && coop::game::EnemyGear::Items == 5);
                bool ok = std::sscanf(line, "EARM %d %x %23s %23s %23s %23s %23s %63s %n", &id, &number, n[0], n[1], n[2], n[3], n[4],
                              sourceStage, &end) == 8 && line[end] == '\0' && coop::night_rules::OwnerOf(number) == id
                    && coop::night_rules::ValidArrow(n[coop::game::EnemyGear::Arrow]);
                for (int i = 0; ok && i < coop::game::EnemyGear::Arrow; i++)
                    ok = coop::night_rules::ValidWeapon(n[i]);
                s_GearNumber = ok ? number : 0;
                g.m_Known = ok;
                if (ok)
                    s_Gear = g;
            } else if (std::strncmp(line, "ESPN ", 5) == 0) {
                /* Vijand zonder kaartnummer bij de partner (night_enemies.hpp) : nummer, naam, staat, leven, wereldmatrix. */
                coop::night_enemies::Msg e;
                float* o = e.m_Mtx;
                char sourceStage[64];
                int end = 0;
                if (std::sscanf(line, "ESPN %d %x %47s %u %d %f %f %f %f %f %f %f %f %f %f %f %f %63s %n", &id, &e.m_Number, e.m_Name,
                        &e.m_State, &e.m_Life, &o[0], &o[1], &o[2], &o[3], &o[4], &o[5], &o[6], &o[7], &o[8], &o[9], &o[10], &o[11],
                        sourceStage, &end) == 18 && line[end] == '\0'
                    && Live() && coop::night_rules::ValidMessage(id, e.m_Number, e.m_Name, e.m_State, e.m_Life) && SaneMtx(o, 20000.0f)
                    && (e.m_Scope = ScopeFromAny(id, sourceStage)).m_PeerTrack != 0) {
                    if (s_GearNumber == e.m_Number)
                        e.m_Gear = s_Gear;
                    coop::night_enemies::g_Incoming.Push(e);
                }
            } else if (std::strncmp(line, "ANML ", 5) == 0) {
                /* Klein of los rondgestrooid dier bij een ander (critters.hpp) : nummer, naam, staat, plek. */
                coop::critters::Msg a;
                char sourceStage[64];
                int end = 0;
                if (std::sscanf(line, "ANML %d %x %31s %u %f %f %f %63s %n", &id, &a.m_Number, a.m_Name, &a.m_State, &a.m_Pos[0],
                        &a.m_Pos[1], &a.m_Pos[2], sourceStage, &end) == 8 && line[end] == '\0'
                    && Live() && coop::critter_rules::ValidMessage(id, a.m_Number, a.m_Name, a.m_State)
                    && std::fabs(a.m_Pos[0]) < 20000.0f && std::fabs(a.m_Pos[1]) < 20000.0f && std::fabs(a.m_Pos[2]) < 20000.0f
                    && (a.m_Scope = ScopeFromAny(id, sourceStage)).m_PeerTrack != 0)
                    coop::critters::g_Incoming.Push(a);
            } else if (std::strncmp(line, "EHAS ", 5) == 0) {
                /* Kaartvijand die de partner heeft (enemy_presence.hpp) : nummer, naam, leven, meeste leven, plek. */
                coop::enemy_presence::Msg e;
                char sourceStage[64];
                int end = 0;
                if (std::sscanf(line, "EHAS %d %x %47s %d %d %f %f %f %63s %n", &id, &e.m_Hash, e.m_Name, &e.m_Life, &e.m_MaxLife,
                        &e.m_Pos[0], &e.m_Pos[1], &e.m_Pos[2], sourceStage, &end) == 9 && line[end] == '\0'
                    && Live() && coop::presence_rules::ValidMessage(id, e.m_Hash, e.m_Name, e.m_Life, e.m_MaxLife)
                    && std::fabs(e.m_Pos[0]) < 20000.0f && std::fabs(e.m_Pos[1]) < 20000.0f && std::fabs(e.m_Pos[2]) < 20000.0f
                    && (e.m_Scope = ScopeFromAny(id, sourceStage)).m_PeerTrack != 0)
                    coop::enemy_presence::g_Incoming.Push(e);
            } else if (std::strncmp(line, "RUNE ", 5) == 0) {
                /* Magnesis of Stasis van de partner : soort, voorwerp, zijn klok, matrix 3x4 in de wereld, scene (rune_share.hpp). */
                coop::rune_share::Move p;
                float* o = p.m_Mtx;
                char sourceStage[64];
                int end = 0;
                if (std::sscanf(line, "RUNE %d %u %x %u %f %f %f %f %f %f %f %f %f %f %f %f %63s %n", &id, &p.m_Kind, &p.m_Hash, &p.m_TimeMs,
                        &o[0], &o[1], &o[2], &o[3], &o[4], &o[5], &o[6], &o[7], &o[8], &o[9], &o[10], &o[11], sourceStage, &end) == 17
                    && line[end] == '\0' && Live() && p.m_Kind <= coop::rune_share::Loose && p.m_Hash != 0 && SaneMtx(o, 20000.0f)
                    && (p.m_Scope = ScopeFromAny(id, sourceStage)).m_PeerTrack != 0) {
                    p.m_From = id;
                    coop::rune_share::g_Incoming.Push(p);
                }
            } else if (std::strncmp(line, "ARRW ", 5) == 0) {
                /* Pijl van de partner : fase, soort, nummer, plek, snelheid, scene (arrows.hpp). */
                coop::arrows::Msg a;
                char sourceStage[64];
                int end = 0;
                if (std::sscanf(line, "ARRW %d %u %u %u %f %f %f %f %f %f %63s %n", &id, &a.m_Phase, &a.m_Kind, &a.m_Number, &a.m_Pos[0],
                        &a.m_Pos[1], &a.m_Pos[2], &a.m_Velocity[0], &a.m_Velocity[1], &a.m_Velocity[2], sourceStage, &end) == 11
                    && line[end] == '\0' && Live() && SaneArrow(a) && (a.m_Scope = ScopeFromAny(id, sourceStage)).m_PeerTrack != 0) {
                    const int row = coop::players::g_Rows.Of(id, coop::players::Many(), coop::players::g_Table);
                    a.m_Row = static_cast<std::uint32_t>(row > 0 ? row : 0);
                    coop::arrows::g_Incoming.Push(a);
                }
            } else if (std::strncmp(line, "RIMP ", 5) == 0) {
                /* Klap van de partner op een voorwerp dat met Stasis stilstaat. */
                coop::rune_share::Impulse p;
                char sourceStage[64];
                int end = 0;
                if (std::sscanf(line, "RIMP %d %x %f %f %f %f %f %f %d %d %d %d %63s %n", &id, &p.m_Hash, &p.m_Impulse[0], &p.m_Impulse[1],
                        &p.m_Impulse[2], &p.m_Point[0], &p.m_Point[1], &p.m_Point[2], &p.m_Args[0], &p.m_Args[1], &p.m_Args[2],
                        &p.m_Args[3], sourceStage, &end) == 13
                    && line[end] == '\0' && Live() && p.m_Hash != 0 && SaneImpulse(p)
                    && (p.m_Scope = ScopeFromAny(id, sourceStage)).m_PeerTrack != 0)
                    coop::rune_share::g_ImpulseIn.Push(p);
            } else if (std::strncmp(line, "RSUM ", 5) == 0) {
                /* Alle klappen op dat voorwerp bij elkaar, volgens de leider : de richtingspijl. */
                coop::rune_share::Sum p;
                char sourceStage[64];
                int end = 0;
                if (std::sscanf(line, "RSUM %d %x %f %f %f %f %f %f %u %63s %n", &id, &p.m_Hash, &p.m_Impulse[0], &p.m_Impulse[1], &p.m_Impulse[2],
                        &p.m_Point[0], &p.m_Point[1], &p.m_Point[2], &p.m_Hits, sourceStage, &end) == 10
                    && line[end] == '\0' && Live() && SaneSum(p) && (p.m_Scope = ScopeFromAny(id, sourceStage)).m_PeerTrack != 0)
                    coop::rune_share::g_SumIn.Push(p);
            } else if (std::sscanf(line, "STATEEND %d", &id) == 1) {
                Logging.Log("[botw-coop] net: volledige status ontvangen van de server (%d vlaggen in zijn geheugen)", id);
            } else if (unsigned flagHash = 0, flagValue = 0; std::sscanf(line, "FLAG %d %x %u", &id, &flagHash, &flagValue) == 3
                       || std::sscanf(line, "FLAGR %d %x %u", &id, &flagHash, &flagValue) == 3) {
                /* FLAGR : drapeau « lune de sang ». Sa mise a 1 s'applique comme les autres ;
                   sa remise a zero chez un autre joueur ne change rien ici (decision D6). */
                if (flagValue == 1)
                    coop::flags::g_Incoming.Push({ flagHash, coop::flags::Change_Set, id == 0, false, id });
            } else if (std::sscanf(line, "FLAGL %d %x %u", &id, &flagHash, &flagValue) == 3) {
                /* Voorwerp dat vanzelf terugkomt : nu hier ook weg, zonder blijvend geheugen. */
                if (flagValue == 1)
                    coop::flags::g_Incoming.Push({ flagHash, coop::flags::Change_Set, id == 0, true });
            } else if (coop::enemy_life::PosMsg pm; std::sscanf(line, "EMTX %d %x %f %f %f %f %f %f %f %f %f %f %f %f %f %n", &pm.m_FromId, &pm.m_Hash, &pm.m_Dist,
                           &pm.m_Mtx[0], &pm.m_Mtx[1], &pm.m_Mtx[2], &pm.m_Mtx[3], &pm.m_Mtx[4], &pm.m_Mtx[5], &pm.m_Mtx[6], &pm.m_Mtx[7],
                           &pm.m_Mtx[8], &pm.m_Mtx[9], &pm.m_Mtx[10], &pm.m_Mtx[11], &enemyStageAt) == 15) {
                pm.m_StageRevision = RevisionFromSpatialMessage(line + enemyStageAt);
                if (pm.m_StageRevision != 0 && SaneMtx(pm.m_Mtx, 100000.0f) && std::isfinite(pm.m_Dist) && pm.m_Dist >= 0.0f && pm.m_Dist < 100000.0f)
                    coop::enemy_life::g_PosIncoming.Push(pm);
            } else if (coop::enemy_life::PosMsg dm; std::sscanf(line, "EDST %d %x %f %n", &dm.m_FromId, &dm.m_Hash, &dm.m_Dist, &enemyStageAt) == 3) {
                /* Distance de celui qui suit la copie de l'autre (NOTES 5.91) : pas de matrice. */
                dm.m_DistOnly = true;
                dm.m_StageRevision = RevisionFromSpatialMessage(line + enemyStageAt);
                if (dm.m_StageRevision != 0 && std::isfinite(dm.m_Dist) && dm.m_Dist >= 0.0f && dm.m_Dist < 100000.0f)
                    coop::enemy_life::g_PosIncoming.Push(dm);
            } else if (coop::enemy_life::PosMsg lm; std::sscanf(line, "EOWN %d %x %u %n", &lm.m_FromId, &lm.m_Hash, &lm.m_Epoch, &enemyStageAt) == 3) {
                /* Arbitrage du serveur (NOTES 6.00) : joueur qui fait foi pour cet ennemi. */
                lm.m_Lease = true;
                lm.m_StageRevision = RevisionFromSpatialMessage(line + enemyStageAt);
                if (lm.m_StageRevision != 0 && lm.m_FromId > 0 && lm.m_FromId < 1000)
                    coop::enemy_life::g_PosIncoming.Push(lm);
            } else if (coop::enemy_life::SeqMsg sm; std::sscanf(line, "EAS %d %x %47s %n%d %n", &sm.m_FromId, &sm.m_Hash, sm.m_Name,
                           &enemyStageAt, &sm.m_Slot, &enemyStageAt) >= 3) {
                /* Creneau absent (3 valeurs) : 0. Hors de 0..1 : ignore. */
                sm.m_StageRevision = RevisionFromSpatialMessage(line + enemyStageAt);
                if (sm.m_StageRevision != 0 && sm.m_Slot >= 0 && sm.m_Slot < coop::enemy_life::SeqSlots)
                    coop::enemy_life::g_SeqIncoming.Push(sm);
            } else if (char missing[48] = {}; std::sscanf(line, "ANIM %d %47s", &id, missing) == 2) {
                if (id == coop::session::g_Remote.Id())
                    coop::anim_state::NotePartnerMissing(missing);
            } else if (coop::cutscene::Demo dm; std::sscanf(line, "DEMO %d %47s %47s", &dm.m_From, dm.m_Event, dm.m_Entry) == 3) {
                if (dm.m_From == coop::session::g_Remote.Id())
                    dm.m_Scope = coop::session::g_Remote.ScopeInStage(coop::game::ReadLoadedStage());
                coop::cutscene::g_Incoming.Push(dm);
            } else if (coop::minigame::OnLine(line)) {
                /* minigame.hpp */
            } else if (coop::cutscene::Demo tk; std::sscanf(line, "TALK %d %47s %47s", &tk.m_From, tk.m_Event, tk.m_Entry) == 3) {
                tk.m_Ms = coop::clock::NowMs();
                coop::dialogue::g_Incoming.Push(tk);
            } else if (std::strncmp(line, "TLINE ", 6) == 0) {
                coop::dialogue::Line cue;
                char stage[64], trailing;
                if (std::sscanf(line, "TLINE %d %u %u %47s %47s %63s %c", &cue.m_From,
                    &cue.m_Conversation, &cue.m_Page, cue.m_Bank, cue.m_Label, stage, &trailing) != 6 ||
                    cue.m_Conversation == 0 || cue.m_Page == 0)
                    return;
                if (std::strcmp(cue.m_Bank, "-") == 0 && std::strcmp(cue.m_Label, "-") == 0)
                    cue.m_Bank[0] = cue.m_Label[0] = '\0';
                else if (!coop::dialogue::MessageToken(cue.m_Bank) || !coop::dialogue::MessageToken(cue.m_Label)
                    || std::strncmp(cue.m_Label, "Near", 4) == 0)
                    return;
                cue.m_Scope = ScopeFromAny(cue.m_From, stage);
#ifdef COOP_TEST_RUTA
                static unsigned s_LastTlineFrom = 0, s_LastTlineId = 0, s_LastTlinePage = 0;
                if (s_LastTlineFrom != static_cast<unsigned>(cue.m_From) || s_LastTlineId != cue.m_Conversation ||
                    s_LastTlinePage != cue.m_Page) {
                    s_LastTlineFrom = static_cast<unsigned>(cue.m_From);
                    s_LastTlineId = cue.m_Conversation;
                    s_LastTlinePage = cue.m_Page;
                    Logging.Log("[botw-coop] dialoog : TLINE J%d %u/%u %s:%s, kaart %s %s",
                        cue.m_From, cue.m_Conversation, cue.m_Page, cue.m_Bank, cue.m_Label, stage,
                        cue.m_Scope.m_PeerTrack != 0 ? "geldig" : "buiten bezoek");
                }
#endif
                if (cue.m_Scope.m_PeerTrack == 0)
                    return;
                coop::dialogue::Line previous;
                const bool heard = coop::dialogue::g_RemoteLine.TryLoad(previous) && previous.m_Scope.Matches(cue.m_Scope);
                if (heard && previous.m_From != cue.m_From) {
                    /* Twee spelers praten tegelijk : wie het eerst was blijft staan tot zijn gesprek dicht is. */
                    if (previous.m_Label[0] != '\0' && coop::clock::NowMs() - previous.m_SeenAt < coop::dialogue::LineLifetimeMs)
                        return;
                } else if (heard) {
                    if (previous.m_Conversation > cue.m_Conversation ||
                        (previous.m_Conversation == cue.m_Conversation && previous.m_Page > cue.m_Page))
                        return;
                    if (previous.SamePage(cue))
                        cue.m_Reveal = previous.m_Reveal;
                }
                cue.m_SeenAt = coop::clock::NowMs();
                coop::dialogue::g_RemoteLine.Store(cue);
            } else if (std::strncmp(line, "TREAD ", 6) == 0) {
                coop::dialogue::Line cue, previous;
                char stage[64], trailing;
                if (!s_DialogueReadCap || std::sscanf(line, "TREAD %d %u %u %d %63s %c", &cue.m_From,
                        &cue.m_Conversation, &cue.m_Page, &cue.m_Reveal, stage, &trailing) != 5 ||
                    cue.m_Reveal < 0 || cue.m_Reveal > coop::dialogue::RevealScale)
                    return;
                cue.m_Scope = ScopeFromAny(cue.m_From, stage);
                if (coop::dialogue::g_RemoteLine.TryLoad(previous) && previous.SamePage(cue) &&
                    previous.m_Label[0] != '\0' && cue.m_Reveal > previous.m_Reveal) {
                    previous.m_Reveal = cue.m_Reveal;
                    coop::dialogue::g_RemoteLine.Store(previous);
                }
            } else if (coop::beast_rotate::Msg bm; std::sscanf(line, "DROT %d %x %f %x", &bm.m_From, &bm.m_Hash, &bm.m_Angle,
                           reinterpret_cast<unsigned*>(&bm.m_Mask)) >= 3) {
                /* 4e valeur facultative : drapeaux d'etat (bits) ; absente = inconnue (-1). Au-dela de 8 bits : ignoree. */
                if (bm.m_Mask < -1 || bm.m_Mask > 0xff)
                    bm.m_Mask = -1;
                /* Inclinaison d'une Creature divine (radians) ; bornee a +-4 pi. File pleine : message perdu,
                   l'emetteur renvoie son angle toutes les 4 s (beast_rotate.cpp). */
                if (bm.m_Hash != 0 && std::isfinite(bm.m_Angle) && std::fabs(bm.m_Angle) < 12.6f)
                    coop::beast_rotate::g_Incoming.Push(bm);
            } else if (std::strncmp(line, "LIFE ", 5) == 0) {
                unsigned lifeHash = 0;
                int life = -1, stageAt = 0;
                int before = 0, longAt = 0;
                if (!Live() || std::sscanf(line, "LIFE %d %x %d %n", &id, &lifeHash, &life, &stageAt) != 3 || life < 0)
                    return;
                if (std::sscanf(line, "LIFE %*d %*x %*d %d %n", &before, &longAt) == 1 && longAt != 0)
                    stageAt = longAt; /* CAP LIFE : ook het leven voor de klap */
                else
                    before = 0;
                if (const auto revision = RevisionFromSpatialMessage(line + stageAt); revision != 0)
                    coop::enemy_life::g_Incoming.Push({ lifeHash, static_cast<std::uint32_t>(life), revision, id, coop::clock::NowUs(),
                                                         static_cast<std::uint32_t>(before > 0 ? before : 0) });
            } else if (float t = 0, moon = -1.0f; std::sscanf(line, "TIME %d %f %d %d %f", &id, &t, &m_days, &m_weather, &moon) >= 4) {
                /* 6e valeur facultative : climat du joueur de reference de la meteo (-1 inconnu). */
                int climate = -1;
                std::sscanf(line, "TIME %*d %*f %*d %*d %*f %d", &climate);
                coop::session::g_RemoteWorld.m_Climate.store(climate, std::memory_order_release);
                auto& world = coop::session::g_RemoteWorld;
                world.m_FromId.store(id, std::memory_order_release);
                world.m_Time.store(t, std::memory_order_release);
                world.m_NumberOfDays.store(m_days, std::memory_order_release);
                world.m_Weather.store(m_weather, std::memory_order_release);
                world.m_BloodMoonTimer.store(moon, std::memory_order_release);
                world.m_Updates.fetch_add(1, std::memory_order_acq_rel);
#ifdef COOP_REMOTE_PAD
            } else if (unsigned long padButtons = 0; std::sscanf(line, "PAD %d %lx %d %d %d", &id, &padButtons, &m_lx, &m_ly, &m_ms) == 5) {
                /* Outil de test : commande de manette venant du pilote. */
                const auto received = coop::clock::NowUs();
                if (padButtons == (1ul << 50) && m_lx == 0 && m_ly == 0)  /* met een plek erbij : reis (input_inject.cpp) */
                    coop::vehicle::g_TestSpawn.store((coop::vehicle::g_TestSpawn.load() / 1000 + 1) * 1000 + (m_ms > 0 && m_ms < 1000 ? m_ms : 0),
                        std::memory_order_release);
                else
                coop::session::g_RemotePad.Write(padButtons, m_lx, m_ly,
                    received / 1000 + static_cast<std::uint64_t>(m_ms > 0 ? m_ms : 0), received);
#ifdef COOP_TEST_RUTA
            } else if (std::strcmp(line, "RUTASTART") == 0) {
                if (Live() && HostIp[0] == 127)
                    coop::ruta_telemetry::g_Enabled.store(true, std::memory_order_relaxed);
            } else if (std::strcmp(line, "RUTASTOP") == 0) {
                coop::ruta_telemetry::g_Enabled.store(false, std::memory_order_relaxed);
#endif
#endif
            } else if (int refusedBy = 0; std::sscanf(line, "REFUSE %d", &refusedBy) == 1) {
                RefuseVersion(refusedBy);
            } else if (std::strcmp(line, "CAP BEAST 1") == 0) {
                if (Live() && coop::config::g_BeastEyes) {
                    coop::encounters::EnableIndexedBeast();
                    Logging.Log("[botw-coop] net: geindexeerde Beest-ogen beschikbaar bij de relay");
                }
            } else if (std::strcmp(line, "CAP LIFE 1") == 0) {
                s_LifeCap = true;
                Logging.Log("[botw-coop] net: twee klappen tegelijk op een vijand tellen allebei");
            } else if (std::strcmp(line, "CAP PT 1") == 0) {
                s_PoseTimeCap = Live();
            } else if (std::strcmp(line, "CAP PULSE 1") == 0) {
                coop::switch_ai::g_PulseCap.store(true, std::memory_order_relaxed);
            } else if (std::strcmp(line, "CAP RSUM 1") == 0) {
                coop::rune_share::g_SumCap.store(true, std::memory_order_relaxed);
            } else if (std::strcmp(line, "CAP MOON 1") == 0) {
                coop::moon_sync::g_Cap.store(true, std::memory_order_release);
                Logging.Log("[botw-coop] net: de server houdt de bloedmaan van de sessie bij");
            } else if (coop::moon_sync::Order moonOrder; std::sscanf(line, "MOON %d %f", &moonOrder.m_Kind, &moonOrder.m_Timer) == 2) {
                std::sscanf(line, "MOON %*d %*f %d", &moonOrder.m_Day);
                if (moonOrder.m_Timer >= 0.0f && moonOrder.m_Timer < 100000.0f)
                    coop::moon_sync::g_Orders.Push(moonOrder);
            } else if (std::strcmp(line, "CAP SKY 1") == 0) {
                coop::sky_sync::g_Cap.store(true, std::memory_order_release);
                Logging.Log("[botw-coop] net: de server houdt het weer van de sessie bij");
            } else if (int near = -1; std::sscanf(line, "SKYN %d", &near) == 1) {
                coop::sky_sync::g_Near.store(near, std::memory_order_release);
            } else if (int skyDay = -1, skyAt = 0; std::sscanf(line, "SKY %d %n", &skyDay, &skyAt) == 1 && skyAt != 0) {
                coop::sky_sync::Table table;
                if (skyDay >= 0 && coop::sky_rules::FromText(line + skyAt, table)) {
                    table.m_Day = skyDay;
                    coop::sky_sync::g_Orders.Push(table);
                }
            } else if (std::strcmp(line, "CAP FIRE 1") == 0) {
                s_FireCap = true;
            } else if (std::strcmp(line, "CAP TO 1") == 0) {
                s_ToCap = true;
                Logging.Log("[botw-coop] net: meer dan twee spelers, persoonlijke berichten krijgen een ontvanger");
            } else if (std::strncmp(line, "MAIL ", 5) == 0) {
                if (Live())
                    coop::mail::OnLine(line);
            } else if (const bool old = std::strncmp(line, "OLDF ", 5) == 0; old || std::strncmp(line, "KRST ", 5) == 0) {
                /* Koroks of oude resten die elke save een keer op nul zet (korok_reset.hpp). */
                const int kind = old ? coop::korok_reset::Leftovers : coop::korok_reset::Koroks;
                coop::korok_reset::List list;
                const bool ok = Live() && coop::korok_reset::Parse(line + 5, list);
                if (ok) {
                    coop::korok_reset::g_List[kind].Store(list);
                    s_KorokTold[kind] = 0;
                }
                Logging.Log("[botw-coop] net: %d %s beginnen opnieuw%s, kenmerk %08x%s", list.m_Count, old ? "oude resten" : "Koroks",
                    list.m_Done ? " (hier al gebeurd)" : "", list.m_Tag, ok ? "" : " : ONLEESBAAR");
            } else if (int host = 0; std::sscanf(line, "HOST %d", &host) == 1) {
                if (Live() && host >= 0 && host <= 2) {
                    coop::host_wait::g_Host.store(static_cast<coop::host_wait::Host>(host), std::memory_order_relaxed);
                    Logging.Log("[botw-coop] net: %s", host == 0 ? "wij zijn de host" : host == 1 ? "de host is er" : "de host is er niet");
                }
            } else if (int mail = 0; std::sscanf(line, "CAP MAIL %d", &mail) == 1) {
                /* 1 aan, 2 aan en er is een andere speler bekend, 0 uit (dezelfde save speelt al ergens anders). */
                coop::mail::g_Others.store(Live() && mail == 2, std::memory_order_release);
                coop::mail::g_Cap.store(Live() && mail > 0, std::memory_order_release);
                Logging.Log("[botw-coop] net: post van de server %d (cadeaus en sleutelvoorwerpen bewaard tot ze in een save staan)", mail);
            } else if (int seats = 0; std::sscanf(line, "FULL %d", &seats) == 1) {
                Logging.Log("[botw-coop] net: de server is vol (%d spelers), nieuwe poging over %u s", seats, static_cast<unsigned>(FullRetryMs / 1000));
                if (!s_FullShown) {
                    char msg[64];
                    std::snprintf(msg, sizeof(msg), Tr("Coop: server is vol (%d spelers)", "Coop: server is full (%d players)"), seats);
                    coop::notify::Post(msg);
                    s_FullShown = true;
                }
                s_RefusedUntilMs = coop::clock::NowMs() + FullRetryMs;
                Disconnect("server vol", true);
            } else if (std::strcmp(line, "CAP ROST 1") == 0) {
                s_RosterCap = Live();
            } else if (std::strcmp(line, "CAP ANIM 1") == 0) {
                s_AnimCap = Live();
            } else if (std::strcmp(line, "CAP TREAD 1") == 0) {
                s_DialogueReadCap = Live();
            } else if (std::strcmp(line, "BEASTMIX") == 0) {
                if (Live() && coop::config::g_BeastEyes)
                    coop::notify::Post(Tr("Ganon-beest: vechtmodus verschilt", "Dark Beast Ganon: fight mode differs"));
            } else if (std::strncmp(line, "CAP TXN ", 8) == 0) {
                char party[40] = {};
                if (std::sscanf(line, "CAP TXN %*d %39s", party) == 1)
                    coop::saves::SetParty(party);
                s_LedgerCap = true;
                /* Pas de renvoi du dernier rapport : apres une simple coupure reseau il serait perime (credit non encore
                   sauvegarde absent) et remettrait l'objet en depot. Un rapport non envoye reste en attente. */
                coop::transfers::g_Ledger.store(true, std::memory_order_release);
                Logging.Log("[botw-coop] net: transferlogboek beschikbaar bij de relay");
            } else if (std::strncmp(line, "NICK ", 5) == 0) {
                char nickname[coop::config::MaxNicknameHex + 1] = {};
                int end = 0;
                if (Live() && std::sscanf(line, "NICK %d %192s%n", &id, nickname, &end) == 2
                    && line[end] == '\0' && id > 0 && id != coop::session::g_LocalId
                    && coop::config::IsNicknameHex(nickname)) {
                    coop::players::g_Table.Nick(id, nickname, coop::clock::NowMs());
                }
            } else if (std::strcmp(line, "WELCOME") == 0) {
                /* Mot de passe accepte (ou relais sans mot de passe) : on entre dans la session. */
                coop::transfers::DropQuickOutgoing(); /* kan sinds de vorige ronde gevuld zijn */
                s_Joined = true;
                coop::host_wait::g_Host.store(coop::host_wait::Host::Unknown, std::memory_order_relaxed);
                coop::host_wait::g_Connected.store(true, std::memory_order_release);
                s_Connection++;
                coop::rupees::OnConnected();
                coop::worlds::OnConnection(true);
                s_RefusedShown = false;
                s_DeniedShown = false;
                constexpr char wants[] = "CAP WANT 1\n"; /* wij melden wat gevolgde vijanden willen (EWNT) */
                if (coop::config::g_EnemyAnim != 0 && !SendAll(s_Fd, wants, sizeof(wants) - 1)) {
                    Disconnect("echec d'envoi");
                    return;
                }
                for (auto& list : coop::korok_reset::g_List)
                    list.Store({}); /* de lijst hoort bij deze server */
                constexpr char mail[] = "CAP MAIL 1\n" /* mail.hpp */
                    "CAP KRST 1\n" "CAP OLDF 1\n" /* korok_reset.hpp */
                    "CAP LIFE 1\n" /* life_rules.hpp */
                    "CAP KILL 1\n" /* encounters.cpp */
                    "CAP SOLO 1\n" /* solo_rules.hpp */
                    "CAP PULSE 1\n" /* switch_ai.hpp */
                    "CAP PT 1\n" /* interp.hpp */
                    "CAP RSUM 1\n" /* rune_share.hpp */
                    "CAP MOON 1\n" /* moon_sync.hpp */
                    "CAP WRLD 1\n" /* worlds.hpp */
                    "CAP SKY 1\n" /* sky_sync.hpp */
                    "CAP ANIM 1\n" /* meetregel van de animaties */
                    "CAP HOST 1\n" /* host_wait.hpp */
                    "CAP ROST 1\n" /* players.hpp */
                    "CAP FIRE 1\n"; /* brandend wapen */
                char pops[32]; /* pops.hpp ; ook het teken voor de relay dat deze mod met drie en vier spelers om kan gaan */
                std::snprintf(pops, sizeof(pops), "CAP POPS %d\n%s", coop::config::g_OtherPops, coop::config::g_Minigames ? "CAP MBEST 1\n" : "");
                if (!SendAll(s_Fd, mail, sizeof(mail) - 1) || !SendAll(s_Fd, pops, std::strlen(pops))) {
                    Disconnect("echec d'envoi");
                    return;
                }
                if (coop::config::g_BeastEyes) {
                    constexpr char request[] = "CAP BEAST 1\n";
                    if (!SendAll(s_Fd, request, sizeof(request) - 1)) {
                        Disconnect("echec de demande de capacite Bete");
                        return;
                    }
                    Logging.Log("[botw-coop] net: geindexeerde ogen gevraagd (oude modus voor bevestiging)");
                }
                if (coop::config::g_Dialogue != static_cast<unsigned>(coop::dialogue::Mode::Individual)) {
                    constexpr char request[] = "CAP TREAD 1\n";
                    if (!SendAll(s_Fd, request, sizeof(request) - 1)) {
                        Disconnect("echec de demande de capacite de dialogue");
                        return;
                    }
                }
                if (coop::config::g_NicknameHex[0] != '\0') {
                    char name[coop::config::MaxNicknameHex + 7];
                    const int length = std::snprintf(name, sizeof(name), "NICK %s\n", coop::config::g_NicknameHex);
                    if (!SendAll(s_Fd, name, static_cast<std::size_t>(length))) {
                        Disconnect("echec d'envoi pseudonyme");
                        return;
                    }
                }
                Logging.Log("[botw-coop] net: toegang tot de sessie geaccepteerd (J%d)", coop::session::g_LocalId.load());
                if (!s_FullShown)  /* na "vol" pas bij RULE FF : WELCOME komt ook als er nog geen plek is */
                    s_ConnectedAt = coop::clock::NowMs();
            } else if (int clockLeft = 0; std::sscanf(line, "RCLK %d %d", &id, &clockLeft) == 2) {
                coop::revive::OnClock(id, clockLeft);
            } else if (int rule = 0; std::sscanf(line, "RULE FF %d", &rule) == 1) {
                /* Elkaar raken : alleen de host kiest (relay --friendly-fire, pvp.hpp). */
                coop::pvp::g_FriendlyFire.store(rule == 1, std::memory_order_relaxed);
                if (s_FullShown) {
                    s_FullShown = false;
                    s_ConnectedAt = coop::clock::NowMs();
                }
                Logging.Log("[botw-coop] elkaar raken : %s (gekozen door de host)", rule == 1 ? "aan" : "uit");
            } else if (std::strcmp(line, "DENY") == 0) {
                /* Mauvais mot de passe : on ne retente qu'apres le meme delai qu'un refus de version. */
                Logging.Log("[botw-coop] net: sessiewachtwoord geweigerd door de relay (wachtwoord %s), nieuwe poging over %u s",
                    coop::config::g_Password[0] != '\0' ? "ingesteld" : "afwezig", static_cast<unsigned>(RefusedRetryMs / 1000));
                if (!s_DeniedShown) {
                    coop::notify::Post(coop::config::g_Password[0] != '\0' ? Tr("Coop: wachtwoord geweigerd door server", "Coop: password rejected by server")
                                                                           : Tr("Coop: server vraagt een wachtwoord", "Coop: server needs a password"));
                    s_DeniedShown = true;
                }
                s_RefusedUntilMs = coop::clock::NowMs() + RefusedRetryMs;
                Disconnect("mot de passe refuse", true);
            } else if (int relayVersion = 0; std::sscanf(line, "HELLO %d %d", &id, &relayVersion) >= 1) {
                /* Relais sans version (ancien) ou d'une autre version : on n'entre pas dans la session. */
                if (relayVersion != coop::protocol::Version) {
                    RefuseVersion(relayVersion);
                    return;
                }
                char challenge[33] = {};
                if (std::sscanf(line, "HELLO %*d %*d %32s", challenge) != 1) {
                    Logging.Log("[botw-coop] net: HELLO zonder uitdaging, verbinding geweigerd");
                    RefuseVersion(relayVersion);
                    return;
                }
                coop::session::g_LocalId = id;
                Logging.Log("[botw-coop] net: de relay wijst ons id J%d toe, antwoord op de uitdaging verzonden", id);
                /* Reponse : SHA-256(defi + mot de passe), le mot de passe ne passe jamais sur le reseau. */
                coop::sha256::Hasher h;
                h.Update(challenge, std::strlen(challenge));
                h.Update(coop::config::g_Password, std::strlen(coop::config::g_Password));
                char auth[6 + 64 + 2] = "AUTH ";
                h.FinishHex(auth + 5);
                auth[69] = '\n';
                auth[70] = '\0';
                if (!SendAll(s_Fd, auth, 70))
                    Disconnect("echec d'envoi");
            } else if (std::sscanf(line, "BYE %d", &id) == 1) {
                g_Byes[id & 15].fetch_add(1);
                if (id == coop::status::g_RemoteLifeFrom.load())
                    coop::status::g_RemoteLifeFrom.store(0);
                coop::revive::OnPartnerGone(id);
                if (coop::session::g_Remote.Id() == id && coop::session::g_Remote.IsActive()) {
                    coop::session::g_Remote.SetInactive();
                    coop::vehicle::g_Remote.Store(coop::vehicle::Pose {});
                    coop::vehicle::g_RemoteParked.Store(coop::vehicle::Parked {});
                    coop::horse::ForgetRemote();
                    coop::status::g_RemoteRevivedAt.store(0);
                    if (!s_RosterCap)
                        PostSeen(id, false);
                }
                if (!s_RosterCap) /* anders komt SEAT hierna */
                    coop::players::g_Table.Gone(id);
                if (id == s_LastRemoteId) {
                    coop::champion_fx::ClearRemote();
                    s_LastRemoteId = 0;
                }
                Logging.Log("[botw-coop] net: J%d heeft de sessie verlaten", id);
            }
        }

        bool ConsumeReceivedLines() {
            using coop::transfers::LineResult;
            std::size_t start = 0;
            bool waiting = false;
            for (std::size_t i = 0; i < s_RxLen; i++) {
                if (s_Rx[i] != '\n')
                    continue;
                if (s_RxSkip) {
                    s_RxSkip = false;
                } else {
                    s_Rx[i] = '\0';
                    const auto transfer = coop::transfers::OnLine(s_Rx + start);
                    if (transfer == LineResult::Retry) {
                        /* Reprendre par cette ligne, avant tout nouvel octet lu sur la socket. */
                        s_Rx[i] = '\n';
                        waiting = true;
                        break;
                    }
                    if (transfer == LineResult::Ignored)
                        HandleLine(s_Rx + start);
                    if (s_Fd < 0)
                        return false; /* Disconnect a déjà vidé le tampon. */
                }
                start = i + 1;
            }
            s_RxLen -= start;
            if (start != 0)
                std::memmove(s_Rx, s_Rx + start, s_RxLen);
            if (!waiting && s_RxLen >= MaxLineLen) {
                s_RxLen = 0; /* Ligne trop longue : ignorer aussi sa suite. */
                s_RxSkip = true;
            }
            return !waiting;
        }

        /* Lit sans bloquer tout ce que le relais a envoye. */
        void Receive() {
            PostConnected(coop::clock::NowMs());
            if (s_Fd < 0 || !ConsumeReceivedLines())
                return;
            for (int guard = 0; guard < 16 && s_Fd >= 0; guard++) {
                const std::size_t space = sizeof(s_Rx) - 1 - s_RxLen;
                const std::uint64_t t0 = coop::clock::NowUs();
                long got;
                if (s_FastRecv) {
                    got = RecvNoWait(s_Rx + s_RxLen, space);
                    const int err = got < 0 ? s_Api.m_GetLastErrno() : 0;
                    const std::uint64_t us = CountReceive(t0);
                    if (got < 0) {
                        const bool empty = WouldBlock(err);
                        s_SlowEmpty = empty && us >= RecvBlockedMs * 1000 ? s_SlowEmpty + 1 : 0;
                        if (!empty || s_SlowEmpty >= 3) {
                            /* Onverwacht : deze verbinding verder via Poll, die merkt een echte breuk zoals vroeger. */
                            Logging.Log("[botw-coop] net: snelle ontvangst gestopt (errno %d, %d trage aanroepen), verder via poll",
                                err, s_SlowEmpty);
                            s_FastRecv = false;
                        }
                        return;
                    }
                    s_SlowEmpty = 0;
                } else {
                    PollFd pfd { s_Fd, PollIn, 0 };
                    const int ready = s_Api.m_Poll(&pfd, 1, 0);
                    if (ready <= 0 || (pfd.m_Revents & PollIn) == 0) {
                        CountReceive(t0);
                        return;
                    }
                    got = s_Api.m_Recv(s_Fd, s_Rx + s_RxLen, space, 0);
                    CountReceive(t0);
                }
                if (got <= 0) {
                    Disconnect("le relais a ferme la connexion");
                    return;
                }
                s_RxLen += static_cast<std::size_t>(got);
                const bool drained = static_cast<std::size_t>(got) < space;

                if (!ConsumeReceivedLines() || drained)
                    return; /* recv incomplet : plus rien en attente, pas de poll de plus */
            }
        }

#ifdef COOP_DUMP_MAIN
        /*
         * Outil d'analyse (-DCOOP_DUMP_MAIN) : envoie l'image memoire du module main
         * au PC (tools/dump_receiver.py). Le fichier recu reste local, hors depot.
         */
        void DumpMainOnce() {
            static bool done = false;
            if (done || s_Fd < 0)
                return;
            done = true;

            const auto& mainInfo = exl::util::GetMainModuleInfo();
            char header[160];
            const int headerLen = std::snprintf(header, sizeof(header),
                "DUMP main base=%lx size=%lx text=%lx rodata=%lx data=%lx\n",
                mainInfo.m_Total.m_Start, mainInfo.m_Total.m_Size,
                mainInfo.m_Text.m_Size, mainInfo.m_Rodata.m_Size, mainInfo.m_Data.m_Size);
            bool ok = SendAll(s_Fd, header, static_cast<std::size_t>(headerLen));
            if (ok)
                ok = SendAll(s_Fd, reinterpret_cast<const void*>(mainInfo.m_Total.m_Start), mainInfo.m_Total.m_Size);
            Logging.Log("[botw-coop] net: dump main (0x%lx bytes) -> %s", mainInfo.m_Total.m_Size, ok ? "verzonden" : "MISLUKT");
        }
#endif

        /*
         * Pose du joueur (MTX) et action ponctuelle (ACT). Envoyees au tick principal (10 Hz) et,
         * entre deux ticks, a chaque nouvelle image du jeu quand quelque chose a change : la pop du
         * partenaire suit alors sans attendre le tick suivant.
         */
        constexpr std::uint32_t FastMs = 10;      /* stap met snelle ontvangst */
        constexpr std::uint32_t PollStepMs = 33;  /* met Poll : zoals vroeger */
        constexpr std::uint64_t PoseMinMs = 25;   /* bovengrens ~40 poses/s, ook bij 60 beelden/s */
        std::uint32_t StepMs() { return s_FastRecv ? FastMs : PollStepMs; }
        std::uint32_t s_PoseFrame = 0;
        std::uint64_t s_PoseSentMs = 0;
        bool s_PoseMoved = false; /* laatst verzonden pose bewoog : stilstand nog een keer melden */
        float s_LastPoseSent[12] = {};
        std::uint64_t s_FastSent = 0, s_FastSteps = 0, s_WorkMs = 0;
        unsigned s_LastAnimSent = ~0u;
        char s_LastStageSent[64] = {};

        /* frame : anim_state::Frames(), gelezen voor de pose. */
        void SendPose(const float mtx[12], const coop::game::LoadedStage& stage, std::uint32_t frame, bool force, std::uint32_t atMs) {
            const std::uint64_t now = coop::clock::NowMs();
            /* Zelfde beeld nog eens sturen lijkt voor de ontvanger op stilstand. */
            if (frame == s_PoseFrame && now - s_PoseSentMs < TickMs)
                return;
            if (!force && now - s_PoseSentMs < PoseMinMs)
                return;
            float moved = 0.0f;
            for (int i = 0; i < 12; i++) {
                const float d = mtx[i] - s_LastPoseSent[i];
                moved += d < 0 ? -d : d;
            }
            const unsigned anim = static_cast<unsigned>(coop::anim_state::Shown());
            if (!force && anim == s_LastAnimSent && std::strncmp(stage.m_Key, s_LastStageSent, sizeof(s_LastStageSent)) == 0) {
                if (moved < 0.01f && !s_PoseMoved)
                    return;
            }
            char line[340];
            const int head = s_PoseTimeCap ? std::snprintf(line, sizeof(line), "PT %u\n", atMs) : 0;
            const int len = head + std::snprintf(line + head, sizeof(line) - head,
                "MTX %.4f %.4f %.4f %.3f %.4f %.4f %.4f %.3f %.4f %.4f %.4f %.3f %u %s\n",
                static_cast<double>(mtx[0]), static_cast<double>(mtx[1]), static_cast<double>(mtx[2]), static_cast<double>(mtx[3]),
                static_cast<double>(mtx[4]), static_cast<double>(mtx[5]), static_cast<double>(mtx[6]), static_cast<double>(mtx[7]),
                static_cast<double>(mtx[8]), static_cast<double>(mtx[9]), static_cast<double>(mtx[10]), static_cast<double>(mtx[11]),
                anim, stage.m_Key);
            if (len > 0 && len < static_cast<int>(sizeof(line)) && SendAll(s_Fd, line, static_cast<std::size_t>(len))) {
                s_Sent++;
                s_PoseFrame = frame;
                s_PoseSentMs = now;
                s_PoseMoved = moved >= 0.01f;
                std::memcpy(s_LastPoseSent, mtx, sizeof(s_LastPoseSent));
                s_LastAnimSent = anim;
                std::snprintf(s_LastStageSent, sizeof(s_LastStageSent), "%s", stage.m_Key);
            } else {
                Disconnect("echec d'envoi");
            }
        }

        void SendAction(bool inGame) {
            /* Effecten op Link : wat van voor nu is, is oud nieuws. */
            const unsigned effects = coop::anim_state::g_LocalEffects.exchange(0, std::memory_order_relaxed);
            const unsigned shock = coop::shock::TakeLocal();
            const bool flash = coop::champion_fx::g_LocalFlash.exchange(false, std::memory_order_relaxed);
            if (!inGame || !Live())
                return;
            const auto send = [](unsigned code) {
                char act[24];
                const int len = std::snprintf(act, sizeof(act), "ACT %u\n", code);
                if (len > 0 && !SendAll(s_Fd, act, static_cast<std::size_t>(len)))
                    Disconnect("echec d'envoi");
            };
            /* Eerst wat hij in de hand heeft, dan de slag of het schot ermee. Elke 2 s opnieuw : wie later meedoet weet het ook. */
            static std::uint8_t s_HoldSent = coop::anim_state::HoldNone;
            static std::uint64_t s_HoldSentMs = 0;
            const std::uint64_t now = coop::clock::NowMs();
            if (const auto hold = coop::anim_state::LocalHold(); hold != s_HoldSent || now - s_HoldSentMs > 2000) {
                s_HoldSent = hold;
                s_HoldSentMs = now;
                send(coop::anim_state::HoldCode + hold);
            }
            /* Alle acties sinds de vorige stap, hoogstens de laatste acht. */
            static std::uint32_t s_ActSent = 0;
            const auto acts = coop::anim_state::g_LocalActions.load(std::memory_order_acquire);
            s_ActSent = coop::anim_state::FirstUnread(s_ActSent, acts, 8);
            for (; s_ActSent != acts && Live(); s_ActSent++)
                send(coop::anim_state::g_LocalRing[s_ActSent % coop::anim_state::ActionRing].load(std::memory_order_relaxed));
            for (unsigned i = 0; effects >> i != 0 && Live(); i++)
                if ((effects >> i & 1u) != 0)
                    send(coop::anim_state::ActFxFirst + i);
            if (shock != 0 && Live())
                send(shock);
            if (flash && Live())
                send(coop::anim_state::ActChargeFlash);
            if (char name[48]; s_AnimCap && Live() && coop::anim_state::NextMissing(name)) {
                char line[64];
                const int len = std::snprintf(line, sizeof(line), "ANIM %s\n", name);
                if (len > 0 && !SendAll(s_Fd, line, static_cast<std::size_t>(len)))
                    Disconnect("echec d'envoi");
            }
        }

        /* Laatst verzonden wapenstanden (WPN). */
        coop::weapons::Pose s_WpnSent[coop::weapons::Slots];

        int FormatWeapon(char* out, std::size_t size, int slot, const coop::weapons::Pose& p) {
            const float* o = p.m_Rel;
            return std::snprintf(out, size,
                "WPN %d %08x %.3f %.3f %.3f %.3f %.3f %.3f %.3f %.3f %.3f %.3f %.3f %.3f %d%s\n", slot, p.m_Crc,
                static_cast<double>(o[0]), static_cast<double>(o[1]), static_cast<double>(o[2]), static_cast<double>(o[3]),
                static_cast<double>(o[4]), static_cast<double>(o[5]), static_cast<double>(o[6]), static_cast<double>(o[7]),
                static_cast<double>(o[8]), static_cast<double>(o[9]), static_cast<double>(o[10]), static_cast<double>(o[11]), p.m_Hand,
                p.m_Fire == 0 || !s_FireCap ? "" : p.m_Fire == 1 ? " 1" : " 2"); /* vuur alleen als het brandt */
        }

        /* Iets dat stilstaat in de wereld : "<head> <12 waarden> <scene>". */
        int FormatParked(char* out, std::size_t size, const char* head, const float* o, const char* stage) {
            return std::snprintf(out, size, "%s %.3f %.3f %.3f %.3f %.3f %.3f %.3f %.3f %.3f %.3f %.3f %.3f %s\n", head,
                static_cast<double>(o[0]), static_cast<double>(o[1]), static_cast<double>(o[2]), static_cast<double>(o[3]),
                static_cast<double>(o[4]), static_cast<double>(o[5]), static_cast<double>(o[6]), static_cast<double>(o[7]),
                static_cast<double>(o[8]), static_cast<double>(o[9]), static_cast<double>(o[10]), static_cast<double>(o[11]), stage);
        }

        /* Merkbaar verplaatst (5 cm) of gedraaid (ongeveer 3 graden). */
        bool MtxChanged(const float* a, const float* b) {
            for (int i = 0; i < 12; i++)
                if (std::fabs(a[i] - b[i]) > 0.05f)
                    return true;
            return false;
        }

        /* Tijdens een aanval : wapens die merkbaar bewogen meteen sturen, samen in een verzending. */
        void SendWeaponsFast() {
            static std::uint32_t lastFrame = 0;
            static std::uint64_t lastMs = 0;
            const std::uint32_t frame = coop::anim_state::Frames();
            const std::uint64_t now = coop::clock::NowMs();
            if (!coop::weapons::g_LocalFast.load(std::memory_order_relaxed) || frame == lastFrame || now - lastMs < PoseMinMs)
                return;
            lastFrame = frame;
            static char buf[coop::weapons::Slots * 256];
            std::size_t used = 0;
            for (int k = 0; k < coop::weapons::Slots; k++) {
                const coop::weapons::Pose p = coop::weapons::g_Local[k].Read();
                if (p.m_Crc == 0 && s_WpnSent[k].m_Crc == 0)
                    continue;
                bool changed = p.m_Crc != s_WpnSent[k].m_Crc || p.m_Hand != s_WpnSent[k].m_Hand
                    || p.m_Fire != s_WpnSent[k].m_Fire;
                for (int i = 0; i < 12 && !changed; i++) {
                    const float d = p.m_Rel[i] - s_WpnSent[k].m_Rel[i];
                    changed = (d < 0 ? -d : d) > (i % 4 == 3 ? 0.03f : 0.08f); /* 3 cm of ~5 graden */
                }
                if (!changed)
                    continue;
                const int len = FormatWeapon(buf + used, sizeof(buf) - used, k, p);
                if (len <= 0 || len >= static_cast<int>(sizeof(buf) - used))
                    break;
                used += static_cast<std::size_t>(len);
                s_WpnSent[k] = p;
            }
            if (used == 0)
                return;
            lastMs = now;
            if (!SendAll(s_Fd, buf, used))
                Disconnect("echec d'envoi");
        }

        /* Voorwerpen die onze speler met Magnesis of Stasis leidt : elk beeld een stand, hier zonder wachten op de tik. */
        void SendRunes(const coop::game::LoadedStage& stage) {
            static char buf[2048];
            std::size_t used = 0;
            const auto add = [&](int len) { used += len > 0 && len < static_cast<int>(sizeof(buf) - used) ? static_cast<std::size_t>(len) : 0; };
            coop::rune_share::Impulse hit;
            while (used < sizeof(buf) - 320 && coop::rune_share::g_ImpulseOut.Pop(hit))
                if (hit.m_Scope.m_StageRevision == stage.m_Revision && SaneImpulse(hit))
                    add(std::snprintf(buf + used, sizeof(buf) - used, "RIMP %08x %.3f %.3f %.3f %.3f %.3f %.3f %d %d %d %d %s\n", hit.m_Hash,
                        static_cast<double>(hit.m_Impulse[0]), static_cast<double>(hit.m_Impulse[1]), static_cast<double>(hit.m_Impulse[2]),
                        static_cast<double>(hit.m_Point[0]), static_cast<double>(hit.m_Point[1]), static_cast<double>(hit.m_Point[2]),
                        hit.m_Args[0], hit.m_Args[1], hit.m_Args[2], hit.m_Args[3], stage.m_Key));
            coop::rune_share::Sum sum;
            while (used < sizeof(buf) - 320 && coop::rune_share::g_SumOut.Pop(sum))
                if (sum.m_Scope.m_StageRevision == stage.m_Revision && SaneSum(sum))
                    add(std::snprintf(buf + used, sizeof(buf) - used, "RSUM %08x %.3f %.3f %.3f %.3f %.3f %.3f %u %s\n", sum.m_Hash,
                        static_cast<double>(sum.m_Impulse[0]), static_cast<double>(sum.m_Impulse[1]), static_cast<double>(sum.m_Impulse[2]),
                        static_cast<double>(sum.m_Point[0]), static_cast<double>(sum.m_Point[1]), static_cast<double>(sum.m_Point[2]), sum.m_Hits,
                        stage.m_Key));
            coop::rune_share::Move m;
            while (used < sizeof(buf) - 320 && coop::rune_share::g_Outgoing.Pop(m)) {
                if (m.m_Scope.m_StageRevision != stage.m_Revision)
                    continue;
                const float* o = m.m_Mtx; /* 4 cijfers voor de draaiing : 3 gaf een zichtbaar trillende rand aan grote blokken */
                add(std::snprintf(buf + used, sizeof(buf) - used,
                    "RUNE %u %08x %u %.4f %.4f %.4f %.3f %.4f %.4f %.4f %.3f %.4f %.4f %.4f %.3f %s\n", m.m_Kind, m.m_Hash, m.m_TimeMs,
                    static_cast<double>(o[0]), static_cast<double>(o[1]), static_cast<double>(o[2]), static_cast<double>(o[3]),
                    static_cast<double>(o[4]), static_cast<double>(o[5]), static_cast<double>(o[6]), static_cast<double>(o[7]),
                    static_cast<double>(o[8]), static_cast<double>(o[9]), static_cast<double>(o[10]), static_cast<double>(o[11]), stage.m_Key));
            }
            if (used != 0 && !SendAll(s_Fd, buf, used))
                Disconnect("echec d'envoi");
        }

        /* Onze pijlen in de vlucht : elk beeld kijken, zonder wachten op de tik. */
        void SendArrows(const coop::game::LoadedStage& stage) {
            static char buf[2048];
            std::size_t used = 0;
            coop::arrows::Msg a;
            const std::uint64_t now = coop::clock::NowMs();
            while (used < sizeof(buf) - 256 && coop::arrows::g_Outgoing.Pop(a)) {
                if (a.m_Scope.m_StageRevision != stage.m_Revision || now - a.m_TimeMs > coop::arrows::MaxAgeMs || !SaneArrow(a))
                    continue;
                const int len = std::snprintf(buf + used, sizeof(buf) - used, "ARRW %u %u %u %.2f %.2f %.2f %.2f %.2f %.2f %s\n", a.m_Phase,
                    a.m_Kind, a.m_Number, static_cast<double>(a.m_Pos[0]), static_cast<double>(a.m_Pos[1]), static_cast<double>(a.m_Pos[2]),
                    static_cast<double>(a.m_Velocity[0]), static_cast<double>(a.m_Velocity[1]), static_cast<double>(a.m_Velocity[2]), stage.m_Key);
                if (len > 0 && len < static_cast<int>(sizeof(buf) - used))
                    used += static_cast<std::size_t>(len);
            }
            if (used != 0 && !SendAll(s_Fd, buf, used))
                Disconnect("echec d'envoi");
        }

        std::uint64_t s_LastStepMs = 0;

        /*
         * Entre deux ticks : envoyer pose et action si elles ont change. Sous Ryujinx chaque appel
         * systeme de ce fil (svcQueryMemory, poll) coute ~15 ms quand le jeu occupe les coeurs :
         * ici rien que des lectures atomiques, et un seul send quand il y a du neuf.
         */
        void FastStep(bool receive) {
            if (!Live())
                return;
            s_LastStepMs = coop::clock::NowMs();
            const bool inGame = coop::game::IsWorldReady();
            SendAction(inGame);
            float mtx[12] = {};
            coop::game::LoadedStage stage;
            std::uint32_t atMs = 0;
            s_FastSteps++;
            const std::uint32_t frame = coop::anim_state::Frames();
            if (inGame && coop::game::ReadStagePose(mtx, stage, &atMs) && Live()) {
                const auto before = s_Sent;
                SendPose(mtx, stage, frame, false, atMs);
                s_FastSent += s_Sent - before;
                if (Live())
                    SendRunes(stage);
                if (Live())
                    SendArrows(stage);
            }
            if (inGame && Live())
                SendWeaponsFast();
            /* Eerst sturen, dan lezen : wachten op ontvangst houdt onze eigen pose niet meer op. */
            if (receive)
                Receive();
        }

        /* Au milieu du travail d'un tick (qui peut prendre 60 ms sous Ryujinx) : meme pas rapide. */
        std::uint64_t s_SecMs[8] = {}, s_SecMark = 0;
        void Mark(int idx) {
            const auto now = coop::clock::NowMs();
            if (idx > 0)
                s_SecMs[idx] += now - s_SecMark;
            s_SecMark = now;
        }

        void MaybeFastStep(int idx) {
            Mark(idx);
            if (coop::clock::NowMs() - s_LastStepMs >= StepMs())
                FastStep(false);
        }

        /*
         * Toetsenbord en muis : regels van de launcher op deze pc (mouse_rules.hpp, ParseLine), nooit van of naar de relay. Een
         * eigen draad, want de netwerkdraad is soms tientallen ms bezig en dan zou de camera haperen. Lezen zonder wachten,
         * een blokkerende aanroep kan onder Ryujinx de andere sockets ophouden. TCP : een keer lezen geeft alles wat er ligt,
         * zodat er nooit een rij oude stappen ontstaat.
         */
        alignas(0x1000) std::uint8_t s_MouseStack[0x4000];
        alignas(0x10)   std::uint8_t s_MouseThread[0x400];

        void MouseMain(void*) {
            constexpr std::uint64_t SilentMs = 2000;   /* de launcher meldt zich elke 0,1 s */
            constexpr std::size_t Least = 4096;        /* altijd om minstens zoveel vragen, zie IconMain */
            static char data[2 * Least];
            for (;; SleepMs(1000)) {
                const int fd = ConnectDesktop(coop::config::g_MousePort.load(std::memory_order_relaxed), SockStream);
                if (fd < 0)
                    continue;
                Logging.Log("[botw-coop] muis : verbonden met de launcher");
                std::size_t length = 0;
                std::uint64_t heard = coop::clock::NowMs();
                bool first = true;
                while (coop::clock::NowMs() - heard < SilentMs) {
                    /* Het enige dat terug gaat : de situatie, een paar tekens en alleen bij verandering. */
                    if (const int situation = coop::mouse_input::SituationToTell(first); situation >= 0) {
                        const char line[] = { 'B', ' ', static_cast<char>('0' + situation), '\n' };
                        if (s_Api.m_Send(fd, line, sizeof(line), 0) != sizeof(line))
                            break;
                    }
                    first = false;
                    alignas(8) std::uint8_t from[32] = {};
                    std::uint32_t fromLen = sizeof(SockAddrIn);
                    const long got = s_Api.m_RecvFrom(fd, data + length, sizeof(data) - length, 0x80 /* niet wachten */, from, &fromLen);
                    if (got == 0)
                        break;
                    if (got > 0) {
                        heard = coop::clock::NowMs();
                        length += static_cast<std::size_t>(got);
                        std::size_t start = 0;
                        coop::mouse::Sample sample;
                        bool fresh = false;
                        for (std::size_t i = 0; i < length; i++)
                            if (data[i] == '\n') {
                                /* Een regel die we niet kennen slaan we over : een nieuwere launcher mag er meer sturen. */
                                if (coop::mouse::Keys keys; coop::mouse::ParseKeys(data + start, data + i, keys))
                                    coop::mouse_input::StoreKeys(keys);
#ifdef COOP_TEST_KIT
                                else if (coop::mouse::Rhythm rhythm; coop::mouse::ParseRhythm(data + start, data + i, rhythm))
                                    coop::mouse_moves::SetRhythm(rhythm);
                                else if (i - start == 1 && data[start] == 'G')
                                    coop::mouse_moves::AskTestBows();
#endif
                                else
                                    fresh |= coop::mouse::ParseLine(data + start, data + i, sample);
                                start = i + 1;
                            }
                        if (fresh)
                            coop::mouse_input::Store(sample);   /* de tellers lopen door : alleen de laatste telt */
                        length -= start;
                        if (length > sizeof(data) - Least)
                            length = 0;
                        else if (start != 0)
                            std::memmove(data, data + start, length);
                    }
                    SleepMs(ReadEvery(5));
                }
                coop::mouse_input::Lost();
                s_Api.m_Close(fd);
                Logging.Log("[botw-coop] muis : verbinding met de launcher weg");
            }
        }

        void StartMouse() {
            if (coop::config::g_MousePort.load(std::memory_order_relaxed) == 0 || s_Api.m_RecvFrom == nullptr)
                return;
            const std::uint32_t rc = s_Api.m_CreateThread(s_MouseThread, MouseMain, nullptr, s_MouseStack, sizeof(s_MouseStack), 16);
            if (rc != 0) {
                Logging.Log("[botw-coop] muis : CreateThread -> 0x%x", rc);
                return;
            }
            s_Api.m_StartThread(s_MouseThread);
        }

        /* Knopplaatjes : regels van de launcher (icon_rules.hpp), net als de muis op een eigen draad en zonder wachten lezen. Zonder
           launcher blijven de plaatjes zoals ze zijn. */
        alignas(0x1000) std::uint8_t s_IconStack[0x4000];
        alignas(0x10)   std::uint8_t s_IconThread[0x400];

        void IconMain(void*) {
            constexpr std::uint64_t SilentMs = 5000;   /* de launcher meldt zich elke seconde */
            /* Altijd om minstens 4096 bytes vragen, net als de muis. Met 2048 mislukte in Ryujinx ongeveer elke tiende keer (KernelSvc
               OutOfResource, 188 keer in een minuut) en was de regel die er lag weg : zo bleef A staan voor wie met het toetsenbord speelt
               (speltest 27-12-2026). De muis en de relay vroegen meer en hadden het niet een keer. */
            constexpr std::size_t Least = 4096;
            static char data[2 * Least];
            int failed = 0;
            for (;; SleepMs(1000)) {
                coop::key_icons::Tick();
                const int fd = ConnectDesktop(coop::config::g_IconPort.load(std::memory_order_relaxed), SockStream);
                if (fd < 0)
                    continue;
                Logging.Log("[botw-coop] knopplaatjes : verbonden met de launcher");
                std::size_t length = 0;
                std::uint64_t heard = coop::clock::NowMs();
                while (coop::clock::NowMs() - heard < SilentMs) {
                    alignas(8) std::uint8_t from[32] = {};
                    std::uint32_t fromLen = sizeof(SockAddrIn);
                    const long got = s_Api.m_RecvFrom(fd, data + length, sizeof(data) - length, 0x80 /* niet wachten */, from, &fromLen);
                    if (got == 0)
                        break;
                    if (got < 0)
                        if (const int err = s_Api.m_GetLastErrno(); !WouldBlock(err) && ++failed % 100 == 1)
                            Logging.Log("[botw-coop] knopplaatjes : lezen mislukt (errno %d, %d keer)", err, failed);
                    if (got > 0) {
                        heard = coop::clock::NowMs();
                        length += static_cast<std::size_t>(got);
                        std::size_t start = 0;
                        for (std::size_t i = 0; i < length; i++)
                            if (data[i] == '\n') {
                                coop::key_icons::Line(data + start, data + i);
                                start = i + 1;
                            }
                        length -= start;
                        if (length > sizeof(data) - Least)
                            length = 0;   /* een regel die nooit eindigt */
                        else if (start != 0)
                            std::memmove(data, data + start, length);
                    }
                    coop::key_icons::Tick();
                    SleepMs(ReadEvery(20));
                }
                coop::key_icons::Lost();
                s_Api.m_Close(fd);
                Logging.Log("[botw-coop] knopplaatjes : verbinding met de launcher weg");
            }
        }

        void StartIcons() {
            if (coop::config::g_IconPort.load(std::memory_order_relaxed) == 0 || s_Api.m_RecvFrom == nullptr)
                return;
            coop::key_command::Install();
            const std::uint32_t rc = s_Api.m_CreateThread(s_IconThread, IconMain, nullptr, s_IconStack, sizeof(s_IconStack), 24);
            if (rc != 0) {
                Logging.Log("[botw-coop] knopplaatjes : CreateThread -> 0x%x", rc);
                return;
            }
            s_Api.m_StartThread(s_IconThread);
        }

        void ThreadMain(void*) {
            /* Laisse le jeu finir son initialisation avant de toucher au reseau. */
            SleepMs(8000);
            coop::config::Load();

            const std::uint32_t nifmRc = s_Api.m_NifmInitialize();
            if (!s_Api.m_SocketIsInitialized()) {
                const std::uint32_t rc = s_Api.m_SocketInitialize(s_SocketPool, SocketPoolSize, SocketAllocPoolSize, 4);
                Logging.Log("[botw-coop] net: nifm::Initialize -> 0x%x, socket::Initialize -> 0x%x", nifmRc, rc);
                if (rc != 0)
                    return;
            } else {
                Logging.Log("[botw-coop] net: nifm::Initialize -> 0x%x, socket al geinitialiseerd door het spel", nifmRc);
            }
            /* Sous Ryujinx, IsNetworkAvailable reste a 0 mais les sockets marchent :
               on demande le reseau sans conditionner la suite au resultat. */
            s_Api.m_NifmSubmitAndWait();
            StartMouse();
            StartIcons();

            std::uint32_t sinceConnectMs = ReconnectEveryMs;

            for (std::uint32_t tick = 0;; tick++) {
                const std::uint64_t tickStartMs = coop::clock::NowMs();
                Mark(0);
                SendDesktopHud();
                if (s_Fd < 0) {
                    sinceConnectMs += TickMs;
                    if (sinceConnectMs >= ReconnectEveryMs && coop::clock::NowMs() >= s_RefusedUntilMs) {
                        sinceConnectMs = 0;
                        TryConnect();
                    }
                }

#ifdef COOP_DUMP_MAIN
                DumpMainOnce();
#else
                /* Le premier démarrage peut recevoir WELCOME avant que le jeu ait créé save:/coop/profile.id. */
                if (Live() && !s_ProfileSent) {
                    if (const char* profile = coop::saves::ProfileId()) {
                        char line[39];
                        const int len = std::snprintf(line, sizeof(line), "PROF %.32s\n", profile);
                        if (SendAll(s_Fd, line, static_cast<std::size_t>(len)))
                            s_ProfileSent = true;
                        else
                            Disconnect("echec d'envoi du profil");
                    }
                }

                /* Hoort deze save bij de wereld van de server ? Na PROF : daaraan herkent hij saves van voor de kenmerken. */
                if (coop::worlds::TakeRejoin() && Live())
                    Disconnect("de save hoort nu bij deze wereld", true);
                for (char line[48]; Live() && s_ProfileSent && coop::worlds::TakeLine(line, sizeof(line)) > 0;)
                    if (!SendAll(s_Fd, line, std::strlen(line)))
                        Disconnect("echec d'envoi");

                coop::game::PlayerState st {};
                const bool inGame = coop::game::ReadPlayer(st)
                    && (st.m_Pos[0] != 0.0f || st.m_Pos[1] != 0.0f || st.m_Pos[2] != 0.0f);

                /*
                 * Etat envoye : la matrice de l'acteur du joueur (rotation + translation),
                 * 12 floats, l'animation et la scene chargee (tools/relay.py).
                 */
                float mtx[12] = {};
                coop::game::LoadedStage spatialStage;
                std::uint32_t poseMs = 0;
                const std::uint32_t poseFrame = coop::anim_state::Frames();
                const bool hasStagePose = coop::game::ReadStagePose(mtx, spatialStage, &poseMs);
                const bool canSendSpatial = inGame && st.m_PlayerActor != 0 && hasStagePose;
                if (canSendSpatial && Live()) {
                    SendPose(mtx, spatialStage, poseFrame, true, poseMs);
                    s_LastStepMs = coop::clock::NowMs();
                }

                /* Action ponctuelle du joueur (attaque, tir, saut, parade) : ACT <code>, des qu'elle change. */
                SendAction(inGame);

                /* Effets visuels ponctuels des Prodiges. Chaque effet a sa propre date d'envoi. */
                {
                    static std::uint64_t sent[coop::champion_fx::Count] {};
                    for (unsigned fx = coop::champion_fx::Wind; fx < coop::champion_fx::Count; fx++) {
                        const auto when = coop::champion_fx::g_Local[fx].load(std::memory_order_relaxed);
                        if (when == sent[fx])
                            continue;
                        sent[fx] = when;
                        if (inGame && Live() && coop::clock::NowMs() - when <= coop::champion_fx::MaxAgeMs) {
                            char line[16];
                            const int len = std::snprintf(line, sizeof(line), "KAGO %u\n", fx);
                            if (len > 0 && !SendAll(s_Fd, line, static_cast<std::size_t>(len)))
                                Disconnect("echec d'envoi");
                        }
                    }
                }

                /* Daruk : répétition pendant la garde, arrêt à réception de 0 ou à expiration. */
                if (Live()) {
                    static unsigned lastShield = 0;
                    static std::uint64_t lastSend = 0;
                    const auto shield = inGame ? coop::champion_fx::g_LocalShield.load(std::memory_order_relaxed) : 0;
                    const auto now = coop::clock::NowMs();
                    if (shield != lastShield || (shield != 0 && now - lastSend >= coop::champion_fx::ShieldRefreshMs)) {
                        char line[16];
                        const int len = std::snprintf(line, sizeof(line), "KAGO %u\n", coop::champion_fx::ShieldCode + shield);
                        if (len <= 0 || !SendAll(s_Fd, line, static_cast<std::size_t>(len))) {
                            Disconnect("echec d'envoi");
                        } else {
                            lastShield = shield;
                            lastSend = now;
                        }
                    }
                }

                /* Cœurs du joueur : une fois par seconde (status.hpp). */
                if (inGame && Live() && tick % 10 == 5 && !coop::minigame_guard::Isolated()) { /* geleende hartjes van een minigame blijven hier */
                    const int life = coop::status::g_LocalLife.load(), maxLife = coop::status::g_LocalMax.load();
                    if (life >= 0 && maxLife > 0) {
                        char hp[48];
                        const int len = std::snprintf(hp, sizeof(hp), "HP %d %d\n", life, maxLife);
                        if (len > 0 && !SendAll(s_Fd, hp, static_cast<std::size_t>(len)))
                            Disconnect("echec d'envoi");
                    }
                }

                /* Dons d'armes (weapons.hpp). */
                for (coop::weapons::Gift gift; Live() && coop::weapons::g_GiftOut.Pop(gift);) {
                    char msg[128];
                    int len = 0;
                    if (gift.m_Kind == coop::weapons::Gift::Kind::Drop) {
                        if (!canSendSpatial || !gift.m_DropScope.Matches(coop::players::WorldScope(spatialStage)))
                            continue;
                        len = std::snprintf(msg, sizeof(msg), "%s %x %s %.2f %.2f %.2f %d %x %d\n", gift.m_Quiet ? "GDRX" : "GDRP", static_cast<unsigned>(gift.m_DropId), gift.m_Name,
                            static_cast<double>(gift.m_Pos[0]), static_cast<double>(gift.m_Pos[1]), static_cast<double>(gift.m_Pos[2]), gift.m_Value,
                            static_cast<unsigned>(gift.m_BonusFlags), static_cast<int>(gift.m_BonusValue));
                    } else if (gift.m_Kind == coop::weapons::Gift::Kind::Pick)
                        len = std::snprintf(msg, sizeof(msg), "GPCK %x %d %d\n", static_cast<unsigned>(gift.m_DropId), gift.m_Owner, gift.m_Reason);
                    else
                        len = std::snprintf(msg, sizeof(msg), "GIFT %s %d %x %d\n", gift.m_Name, gift.m_Value,
                            static_cast<unsigned>(gift.m_BonusFlags), static_cast<int>(gift.m_BonusValue));
                    if (len > 0 && !SendAll(s_Fd, msg, static_cast<std::size_t>(len)))
                        Disconnect("echec d'envoi");
                }

                /* Point charge ou engage : reconciliation par le journal des transferts (saves.hpp, coop_ledger.py). */
                if (Live() && s_LedgerCap && coop::saves::ProfileId() != nullptr) {
                    static coop::saves::LoadReport report;
                    if (coop::saves::TakeLoadReport(report)) {
                        char msg[48];
                        bool sent = true;
                        if (!report.m_Known) {
                            const int len = std::snprintf(msg, sizeof(msg), "TXU %lu\n", static_cast<unsigned long>(report.m_Revision));
                            sent = SendAll(s_Fd, msg, static_cast<std::size_t>(len));
                        } else {
                            /* Intentions des debits que porte ce point : renvoyees avant la reconciliation (idempotent),
                               pour qu'un debit sauvegarde dont l'intention n'a jamais atteint le relais ne se perde pas. */
                            char tx[160];
                            for (int i = 0; sent && i < report.m_Count; i++)
                                if (report.m_Markers[i].m_Kind == 'D' && report.m_Markers[i].m_Name[0] != '\0'
                                        && coop::saves::SameParty(report.m_Markers[i])) {
                                    const auto& m = report.m_Markers[i];
                                    const int n = std::snprintf(tx, sizeof(tx), "TXO %.32s %.47s %d %d %x %d\n", m.m_Id, m.m_Name,
                                                                m.m_Count > 0 ? m.m_Count : 1, m.m_Value, m.m_ModFlags, m.m_ModValue);
                                    sent = SendAll(s_Fd, tx, static_cast<std::size_t>(n));
                                }
                            int len = std::snprintf(msg, sizeof(msg), "TXL %lu\n", static_cast<unsigned long>(report.m_Revision));
                            sent = sent && SendAll(s_Fd, msg, static_cast<std::size_t>(len));
                            for (int i = 0; sent && i < report.m_Count; i++) {
                                if (!coop::saves::SameParty(report.m_Markers[i]))
                                    continue;  /* marqueur d'une autre partie coop : sans objet pour ce journal */
                                len = std::snprintf(msg, sizeof(msg), "TXM %c %.32s\n", report.m_Markers[i].m_Kind, report.m_Markers[i].m_Id);
                                sent = SendAll(s_Fd, msg, static_cast<std::size_t>(len));
                            }
                            sent = sent && SendAll(s_Fd, "TXE\n", 4);
                        }
                        if (!sent)
                            Disconnect("echec d'envoi");
                    }
                }

                MaybeFastStep(1);

                /* Rencontres communes : presence et degats (encounters.cpp). */
                if (Live()) {
                    char enc[144];
                    while (coop::encounters::PopOutgoing(canSendSpatial ? spatialStage : coop::game::LoadedStage{},
                                                        enc, sizeof(enc)))
                        if (!SendAll(s_Fd, enc, std::strlen(enc))) {
                            Disconnect("echec d'envoi");
                            break;
                        }
                }

                /* Marqueurs presents dans tous les points : proposes au solde (TXS, docs/TRANSACTIONS_OBJETS.md). */
                if (Live() && s_LedgerCap) {
                    static coop::saves::Marker settle[16];
                    const int count = coop::saves::TakeSettleCandidates(settle, 16);
                    for (int i = 0; i < count; i++) {
                        char tx[64];
                        const int len = std::snprintf(tx, sizeof(tx), "TXS %c %.32s\n", settle[i].m_Kind, settle[i].m_Id);
                        if (!SendAll(s_Fd, tx, static_cast<std::size_t>(len))) {
                            Disconnect("echec d'envoi");
                            break;
                        }
                    }
                }

                /* Lignes du module des transferts (TXO, TXC). */
                if (Live() && s_LedgerCap) {
                    char tx[176];
                    while (coop::transfers::PopOutgoing(tx, sizeof(tx)))
                        if (!SendAll(s_Fd, tx, std::strlen(tx))) {
                            Disconnect("echec d'envoi");
                            break;
                        }
                }

                /* Snel geven (GIVE, GIVK, GIVR, GIVD, transfers.cpp) : ook zonder logboek. */
                if (Live()) {
                    char give[176], personal[192];
                    while (coop::transfers::PopQuickOutgoing(give, sizeof(give))) {
                        /* Vanaf drie spelers met de ontvanger erachter ; met twee letterlijk dezelfde regel. */
                        const int receiver = coop::transfers::QuickReceiver(give);
                        const int length = static_cast<int>(std::strcspn(give, "\n"));
                        std::snprintf(personal, sizeof(personal), "%.*s%s\n", length, give, To(receiver).c);
                        const bool ok = SendAll(s_Fd, personal, std::strlen(personal));
                        coop::transfers::QuickSent(give, ok);
                        if (!ok) {
                            Disconnect("echec d'envoi");
                            break;
                        }
                    }
                } else {
                    coop::transfers::DropQuickOutgoing(); /* besluit van tijdens het verbreken : terug naar de gever */
                }
                for (char ack[40]; Live() && coop::mail::PopAck(ack, sizeof(ack));)
                    if (!SendAll(s_Fd, ack, std::strlen(ack)))
                        Disconnect("echec d'envoi");

                /* Repas partages (status.hpp). */
                if (const int meal = coop::status::g_PendingMealOut.exchange(0); meal > 0 && Live()) {
                    char msg[32];
                    const int len = std::snprintf(msg, sizeof(msg), "MEAL %d\n", meal);
                    if (len > 0 && !SendAll(s_Fd, msg, static_cast<std::size_t>(len)))
                        Disconnect("echec d'envoi");
                }

                /* Sauvetage par le partenaire : annonce une fois (revive.cpp). */
                if (const int saved = Live() ? coop::revive::g_PendingSaved.exchange(-1) : -1; saved >= 0) {
                    char msg[32];
                    const int len = std::snprintf(msg, sizeof(msg), "SAVED %d%s\n", saved, To(coop::revive::g_SavedBy.load(std::memory_order_relaxed)).c);
                    if (len > 0 && !SendAll(s_Fd, msg, static_cast<std::size_t>(len)))
                        Disconnect("echec d'envoi");
                }

                /* Armure portee : une fois par seconde, meme sans changement (partenaire arrive apres coup). */
                if (inGame && Live() && tick % 10 == 7) {
                    char gear[64];
                    const int len = std::snprintf(gear, sizeof(gear), "GEAR %08x %08x %08x\n", coop::gear::g_Local[0].load(),
                        coop::gear::g_Local[1].load(), coop::gear::g_Local[2].load());
                    if (len > 0 && !SendAll(s_Fd, gear, static_cast<std::size_t>(len)))
                        Disconnect("echec d'envoi");
                }

                /* Armes, bouclier, arc portes (weapons.hpp) : les emplacements occupes a chaque envoi
                   (10 par seconde, ils bougent avec Link), les vides une fois par seconde. */
                if (inGame && Live()) {
                    for (int k = 0; k < coop::weapons::Slots && Live(); k++) {
                        const coop::weapons::Pose p = coop::weapons::g_Local[k].Read();
                        if (p.m_Crc == 0 && s_WpnSent[k].m_Crc == 0 && tick % 10 != 3) /* net leeg geworden : meteen */
                            continue;
                        char wpn[256];
                        const int len = FormatWeapon(wpn, sizeof(wpn), k, p);
                        s_WpnSent[k] = p;
                        if (len > 0 && len < static_cast<int>(sizeof(wpn)) && !SendAll(s_Fd, wpn, static_cast<std::size_t>(len)))
                            Disconnect("echec d'envoi");
                    }
                }

                /* Voertuig (vehicle.hpp) : zoals de wapens, tijdens het rijden elke keer, anders bij een wissel en 1x per s. */
                if (inGame && Live()) {
                    static std::uint32_t s_SentKind = 0;
                    const coop::vehicle::Pose p = coop::vehicle::ReadLocal();
                    if (p.m_Kind != 0 || s_SentKind != 0 || tick % 10 == 4) {
                        const float* o = p.m_Rel;
                        char veh[256];
                        const int len = std::snprintf(veh, sizeof(veh),
                            "VEH %x %.3f %.3f %.3f %.3f %.3f %.3f %.3f %.3f %.3f %.3f %.3f %.3f\n", p.m_Kind,
                            static_cast<double>(o[0]), static_cast<double>(o[1]), static_cast<double>(o[2]), static_cast<double>(o[3]),
                            static_cast<double>(o[4]), static_cast<double>(o[5]), static_cast<double>(o[6]), static_cast<double>(o[7]),
                            static_cast<double>(o[8]), static_cast<double>(o[9]), static_cast<double>(o[10]), static_cast<double>(o[11]));
                        if (len > 0 && len < static_cast<int>(sizeof(veh)) && !SendAll(s_Fd, veh, static_cast<std::size_t>(len)))
                            Disconnect("echec d'envoi");
                        s_SentKind = p.m_Kind;
                    }
                }

                /* Paard (horse.hpp) : net zo. */
                if (inGame && Live()) {
                    static std::uint32_t s_SentBody = 0;
                    const coop::horse::Pose p = coop::horse::ReadLocal();
                    if (p.m_Look.m_Body != 0 || s_SentBody != 0 || tick % 10 == 5) {
                        const coop::horse::Look& l = p.m_Look;
                        const float* o = p.m_Rel;
                        char hors[256];
                        const int len = std::snprintf(hors, sizeof(hors),
                            "HORS %x %x %x %x %x %.3f %.3f %.3f %.3f %.3f %.3f %.3f %.3f %.3f %.3f %.3f %.3f\n",
                            l.m_Body, l.m_Coat, l.m_Mane, l.m_Saddle, l.m_Reins,
                            static_cast<double>(o[0]), static_cast<double>(o[1]), static_cast<double>(o[2]), static_cast<double>(o[3]),
                            static_cast<double>(o[4]), static_cast<double>(o[5]), static_cast<double>(o[6]), static_cast<double>(o[7]),
                            static_cast<double>(o[8]), static_cast<double>(o[9]), static_cast<double>(o[10]), static_cast<double>(o[11]));
                        if (len > 0 && len < static_cast<int>(sizeof(hors)) && !SendAll(s_Fd, hors, static_cast<std::size_t>(len)))
                            Disconnect("echec d'envoi");
                        s_SentBody = l.m_Body;
                    }
                }

                /* Geparkeerde motor (vehicle.hpp) : 1x per s en als hij beweegt ; weg = een keer soort 0. */
                if (canSendSpatial && Live()) {
                    static coop::vehicle::Parked s_SentParked;
                    coop::vehicle::Parked p;
                    if (coop::vehicle::g_LocalParked.TryLoad(p) && p.m_Scope.m_StageRevision == spatialStage.m_Revision
                        && (p.m_Kind != s_SentParked.m_Kind
                            || (p.m_Kind != 0 && (coop::clock::NowMs() - s_SentParked.m_TimeMs >= 1000 || MtxChanged(p.m_Mtx, s_SentParked.m_Mtx))))) {
                        char head[16], parked[256];
                        std::snprintf(head, sizeof(head), "VPRK %x", static_cast<unsigned>(p.m_Kind));
                        const int len = FormatParked(parked, sizeof(parked), head, p.m_Mtx, spatialStage.m_Key);
                        if (len > 0 && len < static_cast<int>(sizeof(parked)) && !SendAll(s_Fd, parked, static_cast<std::size_t>(len)))
                            Disconnect("echec d'envoi");
                        p.m_TimeMs = coop::clock::NowMs();
                        s_SentParked = p;
                    }
                }

                /* Achtergelaten paard (horse.hpp) : net zo, maar een lopend paard hoogstens 5x per s. Ook "weg" af en toe
                   opnieuw : de ander bewaart de plek en kan de eerste keer nog aan het laden zijn geweest. */
                for (int k = 0; k < (coop::config::g_LooseHorses ? 2 : 1) && canSendSpatial && Live(); k++) {
                    static coop::horse::Parked s_SentHorses[2];     /* 1 : het tweede losse paard, HPR2 */
                    coop::horse::Parked& s_SentHorse = s_SentHorses[k];
                    coop::horse::Parked p;
                    if ((k == 0 ? coop::horse::g_LocalParked : coop::horse::g_LocalSecond).TryLoad(p) && p.m_StageRevision == spatialStage.m_Revision) {
                        const coop::horse::Look& l = p.m_Look;
                        const std::uint64_t since = coop::clock::NowMs() - s_SentHorse.m_TimeMs;
                        if (l != s_SentHorse.m_Look
                            || since >= (l.m_Body != 0 ? 1000u : 3000u) || (l.m_Body != 0 && since >= 180 && MtxChanged(p.m_Mtx, s_SentHorse.m_Mtx))) {
                            char head[64], parked[320];
                            std::snprintf(head, sizeof(head), "%s %x %x %x %x %x", k == 0 ? "HPRK" : "HPR2", static_cast<unsigned>(l.m_Body), static_cast<unsigned>(l.m_Coat),
                                static_cast<unsigned>(l.m_Mane), static_cast<unsigned>(l.m_Saddle), static_cast<unsigned>(l.m_Reins));
                            const int len = FormatParked(parked, sizeof(parked), head, p.m_Mtx, spatialStage.m_Key);
                            if (len > 0 && len < static_cast<int>(sizeof(parked)) && !SendAll(s_Fd, parked, static_cast<std::size_t>(len)))
                                Disconnect("echec d'envoi");
                            p.m_TimeMs = coop::clock::NowMs();
                            s_SentHorse = p;
                        }
                    }
                }

                MaybeFastStep(2);

                /* Bombes de la tablette (bombs.hpp) : a chaque envoi quand il y en a une et pendant 2 s apres sa
                   disparition (le partenaire retire sa copie sans attendre, relecture Gemini), puis une fois par seconde. */
                if (canSendSpatial && Live()) {
                    static int s_BombQuiet[coop::bombs::Slots] = {};
                    for (int k = 0; k < coop::bombs::Slots && Live(); k++) {
                        coop::bombs::State b;
                        if (!coop::bombs::g_Local[k].TryLoad(b) || b.m_Scope.m_StageRevision != spatialStage.m_Revision)
                            continue;
                        s_BombQuiet[k] = b.m_Kind != 0 ? 0 : s_BombQuiet[k] + 1;
                        if (b.m_Kind == 0 && s_BombQuiet[k] > 20 && tick % 10 != 4)
                            continue;
                        const float* o = b.m_Mtx;
                        char bomb[256];
                        const int len = std::snprintf(bomb, sizeof(bomb),
                            "BOMB %d %u %u %.3f %.3f %.3f %.3f %.3f %.3f %.3f %.3f %.3f %.3f %.3f %.3f %u %s\n", k, static_cast<unsigned>(b.m_Kind),
                            static_cast<unsigned>(b.m_Serial),
                            static_cast<double>(o[0]), static_cast<double>(o[1]), static_cast<double>(o[2]), static_cast<double>(o[3]),
                            static_cast<double>(o[4]), static_cast<double>(o[5]), static_cast<double>(o[6]), static_cast<double>(o[7]),
                            static_cast<double>(o[8]), static_cast<double>(o[9]), static_cast<double>(o[10]), static_cast<double>(o[11]),
                            static_cast<unsigned>(b.m_Exploded), spatialStage.m_Key);
                        if (len > 0 && len < static_cast<int>(sizeof(bomb)) && !SendAll(s_Fd, bomb, static_cast<std::size_t>(len)))
                            Disconnect("echec d'envoi");
                    }
                }

                {
                    coop::beast_rotate::WheelPhase phase;
                    const auto scope = canSendSpatial ? coop::players::WorldScope(spatialStage)
                                                      : coop::session::SpatialScope{};
                    while (coop::beast_rotate::g_WheelOutgoing.Pop(phase)) {
                        if (!Live() || !phase.m_Scope.Matches(scope) || phase.m_From != coop::session::g_LocalId
                            || coop::clock::NowMs() - phase.m_TimeMs > coop::beast_rotate::WheelLifetimeMs)
                            continue;
                        char line[128];
                        const int len = std::snprintf(line, sizeof(line), "HROT %08x %.6f %.6f %s\n", phase.m_Hash,
                            static_cast<double>(phase.m_Angle), static_cast<double>(phase.m_Velocity), spatialStage.m_Key);
                        if (len > 0 && len < static_cast<int>(sizeof(line)) && !SendAll(s_Fd, line, static_cast<std::size_t>(len)))
                            Disconnect("echec d'envoi");
                    }
                }

                /* Piliers de glace (ice.hpp, NOTES 6.25) : comme les bombes, a chaque envoi tant qu'un pilier existe et 2 s
                   apres sa disparition, puis une fois par seconde. */
                if (canSendSpatial && Live()) {
                    static int s_IceQuiet[coop::ice::Slots] = {};
                    for (int k = 0; k < coop::ice::CopySlots && Live(); k++) {
                        const int row = k / coop::ice::Slots;
                        coop::ice::Shatter request;
                        if (coop::ice::g_ShatterOutgoing[k].TryLoad(request) && request.m_Scope.Matches(coop::players::RowScope(row, spatialStage))
                            && request.m_Owner == coop::players::g_Rows.Owner(row)
                            && coop::clock::NowMs() - request.m_TimeMs <= coop::ice::ShatterLifetimeMs) {
                            char line[128];
                            const int len = std::snprintf(line, sizeof(line), "ICEX %d %d %u %s\n", request.m_Owner,
                                k % coop::ice::Slots, request.m_Serial, spatialStage.m_Key);
                            if (len > 0 && len < static_cast<int>(sizeof(line)) && !SendAll(s_Fd, line, static_cast<std::size_t>(len)))
                                Disconnect("echec d'envoi");
                        }
                    }
                    for (int k = 0; k < coop::ice::Slots && Live(); k++) {
                        coop::ice::State st;
                        if (!coop::ice::g_Local[k].TryLoad(st) || st.m_Scope.m_StageRevision != spatialStage.m_Revision)
                            continue;
                        s_IceQuiet[k] = st.m_Alive != 0 ? 0 : s_IceQuiet[k] + 1;
                        if (st.m_Alive == 0 && s_IceQuiet[k] > 20 && tick % 10 != 6)
                            continue;
                        const float* o = st.m_Mtx;
                        char ice[256];
                        const int len = std::snprintf(ice, sizeof(ice),
                            "ICE %d %u %u %.3f %.3f %.3f %.3f %.3f %.3f %.3f %.3f %.3f %.3f %.3f %.3f %s\n", k,
                            static_cast<unsigned>(st.m_Serial), static_cast<unsigned>(st.m_Alive),
                            static_cast<double>(o[0]), static_cast<double>(o[1]), static_cast<double>(o[2]), static_cast<double>(o[3]),
                            static_cast<double>(o[4]), static_cast<double>(o[5]), static_cast<double>(o[6]), static_cast<double>(o[7]),
                            static_cast<double>(o[8]), static_cast<double>(o[9]), static_cast<double>(o[10]), static_cast<double>(o[11]),
                            spatialStage.m_Key);
                        if (len > 0 && len < static_cast<int>(sizeof(ice)) && !SendAll(s_Fd, ice, static_cast<std::size_t>(len)))
                            Disconnect("echec d'envoi");
                    }
                }

                /* Zelfgelegde kampvuren (campfire.hpp) : bij een verandering en elke seconde, "weg" nog ~2 s. */
                if (canSendSpatial && Live()) {
                    static std::uint32_t s_CampSerial[coop::campfire::Slots] = {}, s_CampState[coop::campfire::Slots] = {};
                    static int s_CampGone[coop::campfire::Slots] = {};
                    for (int k = 0; k < coop::campfire::Slots && Live(); k++) {
                        coop::campfire::Fire f;
                        if (!coop::campfire::g_Local[k].TryLoad(f) || f.m_Serial == 0 || f.m_Scope.m_StageRevision != spatialStage.m_Revision)
                            continue;
                        const bool changed = f.m_Serial != s_CampSerial[k] || f.m_State != s_CampState[k];
                        s_CampSerial[k] = f.m_Serial;
                        s_CampState[k] = f.m_State;
                        if (f.m_State != coop::campfire::State_Gone || changed)
                            s_CampGone[k] = 0;
                        else
                            s_CampGone[k]++;
                        if (s_CampGone[k] > 20 || (!changed && tick % 10 != 3))
                            continue;
                        char camp[160];
                        const int len = std::snprintf(camp, sizeof(camp), "CAMP %d %u %u %.3f %.3f %.3f %s\n", k,
                            static_cast<unsigned>(f.m_Serial), static_cast<unsigned>(f.m_State), static_cast<double>(f.m_Pos[0]),
                            static_cast<double>(f.m_Pos[1]), static_cast<double>(f.m_Pos[2]), spatialStage.m_Key);
                        if (len > 0 && len < static_cast<int>(sizeof(camp)) && !SendAll(s_Fd, camp, static_cast<std::size_t>(len)))
                            Disconnect("verzenden mislukt");
                    }
                }

                /* Vraag aan de maker van een kampvuur : een keer per verandering van onze kopie. */
                if (canSendSpatial && Live()) {
                    static std::uint64_t s_Asked[coop::campfire::CopySlots] = {};
                    for (int k = 0; k < coop::campfire::CopySlots && Live(); k++) {
                        const int row = k / coop::campfire::Slots;
                        coop::campfire::Ask ask;
                        if (!coop::campfire::g_AskOutgoing[k].TryLoad(ask) || ask.m_Serial == 0 || ask.m_TimeMs == s_Asked[k])
                            continue;
                        s_Asked[k] = ask.m_TimeMs;
                        if (!ask.m_Scope.Matches(coop::players::RowScope(row, spatialStage)) || ask.m_Owner != coop::players::g_Rows.Owner(row)
                            || coop::clock::NowMs() - ask.m_TimeMs > coop::campfire::AskLifetimeMs)
                            continue;
                        char line[128];
                        const int len = std::snprintf(line, sizeof(line), "CAMX %d %d %u %u %s\n", ask.m_Owner, k % coop::campfire::Slots,
                            static_cast<unsigned>(ask.m_Serial), ask.m_Lit ? 1u : 0u, spatialStage.m_Key);
                        if (len > 0 && len < static_cast<int>(sizeof(line)) && !SendAll(s_Fd, line, static_cast<std::size_t>(len)))
                            Disconnect("verzenden mislukt");
                    }
                }

                if (Live() && canSendSpatial)
                    ResendKept(std::strcmp(spatialStage.m_Key, "MainField") == 0);

                /* Objets detruits (vanish.hpp, NOTES 6.28) : envoyes des qu'ils sont en file, jetes apres 3 s. */
                {
                    coop::vanish::Msg vm;
                    /* Wat kapot blijft veroudert niet : na een haperende verbinding alsnog, anders staat het er bij allebei weer.
                       De relay bewaart het bij de scene van nu, dus alleen van open wereld naar open wereld. */
                    while (Live() && canSendSpatial && coop::vanish::g_Outgoing.Pop(vm)) {
                        const bool late = coop::vanish::g_GameFrame.load(std::memory_order_relaxed) - vm.m_Frame > coop::vanish::MaxAgeFrames;
                        if (late && !(vm.m_Keep && vm.m_Field && std::strcmp(spatialStage.m_Key, "MainField") == 0))
                            continue;
                        char vl[32];
                        if (vm.m_Back) {
                            const int back = std::snprintf(vl, sizeof(vl), "REGR %08x\n", vm.m_Hash);
                            if (!SendAll(s_Fd, vl, static_cast<std::size_t>(back)))
                                Disconnect("verzenden mislukt");
                            continue;
                        }
                        const int len = std::snprintf(vl, sizeof(vl), vm.m_Keep ? "ODEL %08x 1\n" : "ODEL %08x\n", vm.m_Hash);
                        if (vm.m_Keep && vm.m_Field && std::strcmp(spatialStage.m_Key, "MainField") == 0)
                            SendKept(vl, true);
                        else if (len > 0 && len < static_cast<int>(sizeof(vl)) && !SendAll(s_Fd, vl, static_cast<std::size_t>(len)))
                            Disconnect("echec d'envoi");
                    }
                }

                /* Omgehakte bomen (trees.hpp). */
                {
                    coop::trees::Msg tm;
                    /* Een omgehakte boom en zijn kapotte stam verouderen niet : na een haperende verbinding alsnog, anders staan
                       ze bij de ander nog (en na laden weer hier, want de relay onthoudt ze). */
                    while (Live() && inGame && coop::trees::g_Outgoing.Pop(tm)) {
                        if (tm.m_Back && coop::vanish::g_GameFrame.load(std::memory_order_relaxed) - tm.m_Frame > coop::vanish::MaxAgeFrames)
                            continue;
                        char tl[64];
                        const int len = tm.m_Trunk || tm.m_Back ? std::snprintf(tl, sizeof(tl), tm.m_Back ? "REGR %08x\n" : "TRNK %08x\n", tm.m_Hash)
                            : std::snprintf(tl, sizeof(tl), "TREE %08x %.3f %.3f %.3f\n", tm.m_Hash,
                                static_cast<double>(tm.m_Dir[0]), static_cast<double>(tm.m_Dir[1]), static_cast<double>(tm.m_Dir[2]));
                        if (!tm.m_Trunk && !tm.m_Back)
                            SendKept(tl, true);
                        else if (len > 0 && len < static_cast<int>(sizeof(tl)) && !SendAll(s_Fd, tl, static_cast<std::size_t>(len)))
                            Disconnect("verzenden mislukt");
                    }
                }

                /* Etats des torches d'enigme : envoyes des qu'ils sont en file, jetes apres 3 s. */
                {
                    coop::torches::Msg tm;
                    while (Live() && coop::torches::g_Outgoing.Pop(tm)) {
                        if (!inGame || coop::torches::g_GameFrame.load(std::memory_order_relaxed) - tm.m_Frame > coop::torches::MaxAgeFrames)
                            continue;
                        char tl[32];
                        const int len = std::snprintf(tl, sizeof(tl), "%s %08x%s\n", tm.m_Lit ? "TRCH" : "TROF", tm.m_Hash,
                            tm.m_Lit && tm.m_Fireplace ? " 1" : "");
                        if (len > 0 && len < static_cast<int>(sizeof(tl)) && !SendAll(s_Fd, tl, static_cast<std::size_t>(len)))
                            Disconnect("echec d'envoi");
                    }
                }

                /* Interrupteurs a IA : ne pas transmettre une impulsion de la visite precedente. */
                {
                    const auto scope = canSendSpatial ? coop::players::WorldScope(spatialStage)
                                                      : coop::session::SpatialScope {};
                    coop::switch_ai::Msg am;
                    while (Live() && coop::switch_ai::g_Outgoing.Pop(am)) {
                        const auto maxAge = am.m_Hash == coop::switch_ai::WaterTimerHash
                            ? coop::switch_ai::WaterLeaseFrames : coop::switch_ai::MaxAgeFrames;
                        if (!am.m_Scope.Matches(scope) || coop::switch_ai::g_GameFrame.load(std::memory_order_relaxed) - am.m_Frame > maxAge)
                            continue;
                        char al[48];
                        const int len = am.m_PulseUs != 0
                            ? std::snprintf(al, sizeof(al), "PULSE %08x %u\n", am.m_Hash, am.m_On ? 1u : 0u)
                            : std::snprintf(al, sizeof(al), "SWAI %08x %u %u\n", am.m_Hash, am.m_On ? 1u : 0u, am.m_Ver);
                        if (len > 0 && len < static_cast<int>(sizeof(al)) && !SendAll(s_Fd, al, static_cast<std::size_t>(len)))
                            Disconnect("echec d'envoi");
                    }
                }

                MaybeFastStep(3);

                /* Plateaux gyroscopiques (gyro.hpp, NOTES 6.31) : envoyes des qu'ils sont en file, jetes apres 1 s. */
                {
                    coop::gyro::Msg gm;
                    while (Live() && coop::gyro::g_Outgoing.Pop(gm)) {
                        if (!inGame || coop::gyro::g_GameFrame.load(std::memory_order_relaxed) - gm.m_Frame > coop::gyro::MaxAgeFrames)
                            continue;
                        char gl[192];
                        const float* r = gm.m_Rot;
                        const int len = std::snprintf(gl, sizeof(gl), "GYRO %08x %.5f %.5f %.5f %.5f %.5f %.5f %.5f %.5f %.5f\n", gm.m_Hash,
                            static_cast<double>(r[0]), static_cast<double>(r[1]), static_cast<double>(r[2]), static_cast<double>(r[3]),
                            static_cast<double>(r[4]), static_cast<double>(r[5]), static_cast<double>(r[6]), static_cast<double>(r[7]),
                            static_cast<double>(r[8]));
                        if (len > 0 && len < static_cast<int>(sizeof(gl)) && !SendAll(s_Fd, gl, static_cast<std::size_t>(len)))
                            Disconnect("echec d'envoi");
                    }
                }

                /* Carte partagee (map_share.hpp) : punaises et tampons, envoyes des qu'ils sont en file. */
                {
                    coop::map_share::Msg mm;
                    while (Live() && coop::map_share::g_Outgoing.Pop(mm)) {
                        if (mm.m_Kind == 0 && mm.m_Gen != coop::map_share::g_OutGen.load(std::memory_order_relaxed))
                            continue; /* punaise d'avant une absence : remplacee par l'envoi complet */
                        char ml[96];
                        const int len = mm.m_Kind == 0
                            ? std::snprintf(ml, sizeof(ml), "MPIN %d %d %.2f %.2f %.2f %d\n", mm.m_A, mm.m_B, static_cast<double>(mm.m_Pos[0]),
                                  static_cast<double>(mm.m_Pos[1]), static_cast<double>(mm.m_Pos[2]), mm.m_Init)
                            : std::snprintf(ml, sizeof(ml), "MSTP %d %d %.2f %.2f %.2f\n", mm.m_A, mm.m_B, static_cast<double>(mm.m_Pos[0]),
                                  static_cast<double>(mm.m_Pos[1]), static_cast<double>(mm.m_Pos[2]));
                        if (len > 0 && len < static_cast<int>(sizeof(ml)) && !SendAll(s_Fd, ml, static_cast<std::size_t>(len)))
                            Disconnect("echec d'envoi");
                    }
                }

                /* Gedeelde rupees (rupees.hpp) : RUPJ en RUP, meteen verzonden. */
                {
                    char rl[96];
                    for (int len = 0; Live() && (len = coop::rupees::TakeLine(rl, sizeof(rl))) > 0;)
                        if (!SendAll(s_Fd, rl, static_cast<std::size_t>(len)))
                            Disconnect("echec d'envoi");
                }

                /* Elkaar raken (pvp.hpp) en gedeelde kleding (item_share.hpp) : meteen verzonden. */
                {
                    coop::pvp::Hit ph;
                    while (Live() && coop::pvp::g_Outgoing.Pop(ph)) {
                        char pl[64];
                        const Receiver to = To(ph.m_To);
                        const int extra = ph.m_Level < 0 ? 0 : std::snprintf(pl, sizeof(pl), "PVPE %d %d%s\n", ph.m_Element, ph.m_Level, to.c);
                        const int len = extra + std::snprintf(pl + extra, sizeof(pl) - static_cast<std::size_t>(extra), "PVP %d %d%s\n", ph.m_Kind, ph.m_Amount, to.c);
                        if (len > 0 && len < static_cast<int>(sizeof(pl)) && !SendAll(s_Fd, pl, static_cast<std::size_t>(len)))
                            Disconnect("echec d'envoi");
                    }
                    /* Teleportverzoek en antwoord (tpa.hpp). */
                    if (Live()) {
                        char tl[32];
                        for (coop::tpa::Wire w; Live() && coop::tpa::g_Outgoing.Pop(w);) {
                            const int len = std::snprintf(tl, sizeof(tl), "%s %d%s\n", w.m_Request ? "TPQ" : "TPR", w.m_Value, To(w.m_Peer).c);
                            if (!SendAll(s_Fd, tl, static_cast<std::size_t>(len)))
                                Disconnect("echec d'envoi");
                        }
                        /* Wij reizen naar iemand die niet onze maat is : de server houdt hem zolang als onze maat vast. */
                        static int s_Mate = 0;
                        static std::uint64_t s_MateAt = 0;
                        const int mate = s_RosterCap ? coop::session::g_WantMate.load(std::memory_order_relaxed) : 0;
                        if (Live() && mate != 0 && (mate != s_Mate || coop::clock::NowMs() - s_MateAt >= 5000)) {
                            s_MateAt = coop::clock::NowMs();
                            const int len = std::snprintf(tl, sizeof(tl), "MATE %d 15\n", mate);
                            if (!SendAll(s_Fd, tl, static_cast<std::size_t>(len)))
                                Disconnect("echec d'envoi");
                        }
                        s_Mate = mate;
                        for (int side = 0, state = 0, ms = 0; Live() && coop::tpa::TakeReport(side, state, ms);) {
                            const int len = std::snprintf(tl, sizeof(tl), "TPH %d %d %d\n", side, state, ms);
                            if (!SendAll(s_Fd, tl, static_cast<std::size_t>(len)))
                                Disconnect("echec d'envoi");
                        }
                    }
                    coop::item_share::Msg am;
                    while (Live() && coop::item_share::g_Outgoing.Pop(am)) {
                        char al[80];
                        const int len = std::snprintf(al, sizeof(al), "%s %s\n",
                            coop::item_share_rules::IsArmor(am.m_Name) ? "ARMR" : "KITM", am.m_Name);
                        if (len > 0 && len < static_cast<int>(sizeof(al)) && !SendAll(s_Fd, al, static_cast<std::size_t>(len)))
                            Disconnect("echec d'envoi");
                    }
                    coop::quest_share::Msg qm;
                    while (Live() && coop::quest_share::g_Outgoing.Pop(qm)) {
                        char al[128];
                        const int len = std::snprintf(al, sizeof(al), "QRWD %08x %s %d %d %d\n", qm.m_Flag, qm.m_Name, qm.m_Type,
                            qm.m_Value, qm.m_Count);
                        if (len > 0 && len < static_cast<int>(sizeof(al)))
                            SendKept(al, false);
                    }
                }

                /* Interrupteurs au sol (switches.hpp, NOTES 6.27) : envoyes des qu'ils sont en file. */
                {
                    coop::switches::Msg sm;
                    while (Live() && coop::switches::g_Outgoing.Pop(sm)) {
                        if (!inGame || coop::switches::g_GameFrame.load(std::memory_order_relaxed) - sm.m_Frame > coop::switches::MaxAgeFrames)
                            continue;
                        char sl[48];
                        const int len = std::snprintf(sl, sizeof(sl), "SWST %08x %u\n", sm.m_Hash, sm.m_Pressed);
                        if (len > 0 && len < static_cast<int>(sizeof(sl)) && !SendAll(s_Fd, sl, static_cast<std::size_t>(len)))
                            Disconnect("echec d'envoi");
                    }
                }

                /* Departs de feu (fire.hpp, NOTES 6.24) : envoyes des qu'ils sont en file. */
                {
                    coop::fire::Event fe;
                    while (Live() && coop::fire::g_Outgoing.Pop(fe)) {
                        if (!canSendSpatial || fe.m_Scope.m_StageRevision != spatialStage.m_Revision
                            || coop::fire::g_GameFrame.load(std::memory_order_relaxed) - fe.m_Frame > coop::fire::MaxAgeFrames)
                            continue;
                        char fl[128];
                        const int len = std::snprintf(fl, sizeof(fl), "FIRE %u %.2f %.2f %.2f %s\n", static_cast<unsigned>(fe.m_Kind),
                            static_cast<double>(fe.m_Pos[0]), static_cast<double>(fe.m_Pos[1]), static_cast<double>(fe.m_Pos[2]),
                            spatialStage.m_Key);
                        if (len > 0 && len < static_cast<int>(sizeof(fl)) && !SendAll(s_Fd, fl, static_cast<std::size_t>(len)))
                            Disconnect("echec d'envoi");
                    }
                }

                /* Gemaaid en brandend gras (grass.hpp). */
                {
                    const auto grassFrame = coop::grass::g_GameFrame.load(std::memory_order_relaxed);
                    char gl[160];
                    coop::grass::Cut gc;
                    while (Live() && coop::grass::g_CutOut.Pop(gc)) {
                        if (!canSendSpatial || gc.m_Scope.m_StageRevision != spatialStage.m_Revision
                            || coop::grass::TooOld(grassFrame, gc.m_Frame))
                            continue;
                        const int len = std::snprintf(gl, sizeof(gl), "GRAS %d %u %.2f %.2f %.2f %.2f %.2f %s\n", gc.m_Kind, gc.m_Flags,
                            static_cast<double>(gc.m_Pos[0]), static_cast<double>(gc.m_Pos[1]), static_cast<double>(gc.m_Pos[2]),
                            static_cast<double>(gc.m_Radius), static_cast<double>(gc.m_Power), spatialStage.m_Key);
                        if (len > 0 && len < static_cast<int>(sizeof(gl)) && !SendAll(s_Fd, gl, static_cast<std::size_t>(len)))
                            Disconnect("echec d'envoi");
                    }
                    coop::grass::Burn gb;
                    while (Live() && coop::grass::g_BurnOut.Pop(gb)) {
                        if (!canSendSpatial || gb.m_Scope.m_StageRevision != spatialStage.m_Revision
                            || coop::grass::TooOld(grassFrame, gb.m_Frame))
                            continue;
                        const int len = std::snprintf(gl, sizeof(gl), "BRND %d %d %x %x %s\n", gb.m_Tile[0], gb.m_Tile[1], gb.m_Bits[0],
                            gb.m_Bits[1], spatialStage.m_Key);
                        if (len > 0 && len < static_cast<int>(sizeof(gl)) && !SendAll(s_Fd, gl, static_cast<std::size_t>(len)))
                            Disconnect("echec d'envoi");
                    }
                }

                /* Brandende kisten, bomen, vijanden ... (burning.hpp). */
                {
                    const auto frame = coop::burning::g_GameFrame.load(std::memory_order_relaxed);
                    coop::burning::Msg m;
                    while (Live() && coop::burning::g_Outgoing.Pop(m)) {
                        if (!canSendSpatial || m.m_Scope.m_StageRevision != spatialStage.m_Revision
                            || frame > m.m_Frame + coop::burning::MaxAgeFrames)
                            continue;
                        char line[112];
                        const int len = std::snprintf(line, sizeof(line), "OFIR %08x %d %s\n", m.m_Hash, m.m_Fire, spatialStage.m_Key);
                        if (len > 0 && len < static_cast<int>(sizeof(line)) && !SendAll(s_Fd, line, static_cast<std::size_t>(len)))
                            Disconnect("verzenden mislukt");
                    }
                }

                /* Kaartvijanden die de partner misschien niet heeft (enemy_presence.hpp). */
                {
                    coop::enemy_presence::Msg he;
                    while (Live() && coop::enemy_presence::g_Outgoing.Pop(he)) {
                        if (!canSendSpatial || he.m_Scope.m_StageRevision != spatialStage.m_Revision
                            || coop::clock::NowMs() - he.m_TimeMs > coop::enemy_presence::MaxAgeMs)
                            continue;
                        char hl[256];
                        const int len = std::snprintf(hl, sizeof(hl), "EHAS %08x %s %d %d %.2f %.2f %.2f %s\n", he.m_Hash, he.m_Name, he.m_Life,
                            he.m_MaxLife, static_cast<double>(he.m_Pos[0]), static_cast<double>(he.m_Pos[1]), static_cast<double>(he.m_Pos[2]),
                            spatialStage.m_Key);
                        if (len > 0 && len < static_cast<int>(sizeof(hl)) && !SendAll(s_Fd, hl, static_cast<std::size_t>(len)))
                            Disconnect("echec d'envoi");
                    }
                }

                /* Kleine en los rondgestrooide dieren (critters.hpp). */
                {
                    coop::critters::Msg am;
                    while (Live() && coop::critters::g_Outgoing.Pop(am)) {
                        if (!canSendSpatial || am.m_Scope.m_StageRevision != spatialStage.m_Revision
                            || coop::clock::NowMs() - am.m_TimeMs > coop::critters::MaxAgeMs)
                            continue;
                        char al[160];
                        const int len = std::snprintf(al, sizeof(al), "ANML %08x %s %u %.1f %.1f %.1f %s\n", am.m_Number, am.m_Name, am.m_State,
                            static_cast<double>(am.m_Pos[0]), static_cast<double>(am.m_Pos[1]), static_cast<double>(am.m_Pos[2]),
                            spatialStage.m_Key);
                        if (len > 0 && len < static_cast<int>(sizeof(al)) && !SendAll(s_Fd, al, static_cast<std::size_t>(len)))
                            Disconnect("verzenden mislukt");
                    }
                }

                /* Vijanden zonder kaartnummer (night_enemies.hpp). */
                {
                    coop::night_enemies::Msg ne;
                    while (Live() && coop::night_enemies::g_Outgoing.Pop(ne)) {
                        if (!canSendSpatial || ne.m_Scope.m_StageRevision != spatialStage.m_Revision
                            || coop::clock::NowMs() - ne.m_TimeMs > coop::night_enemies::MaxAgeMs)
                            continue;
                        const float* m = ne.m_Mtx;
                        char nl[384];
                        const auto& g = ne.m_Gear.m_Items;
                        if (ne.m_State == coop::night_rules::Alive && ne.m_Gear.m_Known) {
                            const int gl = std::snprintf(nl, sizeof(nl), "EARM %08x %s %s %s %s %s %s\n", ne.m_Number, g[0], g[1], g[2], g[3],
                                g[coop::game::EnemyGear::Arrow], spatialStage.m_Key);
                            if (gl > 0 && gl < static_cast<int>(sizeof(nl)) && !SendAll(s_Fd, nl, static_cast<std::size_t>(gl))) {
                                Disconnect("echec d'envoi");
                                break;
                            }
                        }
                        const int len = std::snprintf(nl, sizeof(nl),
                            "ESPN %08x %s %u %d %.4f %.4f %.4f %.3f %.4f %.4f %.4f %.3f %.4f %.4f %.4f %.3f %s\n", ne.m_Number, ne.m_Name,
                            ne.m_State, ne.m_Life, static_cast<double>(m[0]), static_cast<double>(m[1]), static_cast<double>(m[2]),
                            static_cast<double>(m[3]), static_cast<double>(m[4]), static_cast<double>(m[5]), static_cast<double>(m[6]),
                            static_cast<double>(m[7]), static_cast<double>(m[8]), static_cast<double>(m[9]), static_cast<double>(m[10]),
                            static_cast<double>(m[11]), spatialStage.m_Key);
                        if (len > 0 && len < static_cast<int>(sizeof(nl)) && !SendAll(s_Fd, nl, static_cast<std::size_t>(len)))
                            Disconnect("echec d'envoi");
                    }
                }

                MaybeFastStep(4);

                /* Etat du monde : une fois par seconde (heure, jours, meteo). */
                coop::game::WorldState world {};
                const bool hasWorld = coop::game::ReadWorld(world);
                static bool timeTold = false; /* na het verbinden meteen, voor STATE : de relay ziet dan eerst of onze wereld achterloopt */
                if (!Live())
                    timeTold = false;
                if (inGame && hasWorld && Live() && (tick % 10 == 0 || !timeTold)) {
                    timeTold = true;
                    char line[96];
                    /* 5e valeur : notre climat (la meteo n'est suivie que dans le meme climat, protocole v3). */
                    const int len = std::snprintf(line, sizeof(line), "%sTIME %.3f %d %d %.1f %d\n",
                        !coop::moon_sync::g_Cap.load(std::memory_order_acquire) ? "" : coop::moon_sync::g_Red.load(std::memory_order_acquire) ? "MOON 1\n" : "MOON 0\n",
                        static_cast<double>(world.m_Time), world.m_NumberOfDays, world.m_Weather, static_cast<double>(world.m_BloodMoonTimer),
                        world.m_Climate);
                    if (!(len > 0 && SendAll(s_Fd, line, static_cast<std::size_t>(len))))
                        Disconnect("echec d'envoi");
                    /* Weertabel, na de TIME van dezelfde dag : de relay telt alleen de dag van de sessie. */
                    static coop::sky_sync::Table sky;
                    for (coop::sky_sync::Table newer; coop::sky_sync::g_Reports.Pop(newer);)
                        sky = newer;
                    if (sky.m_Day >= 0 && sky.m_Day <= world.m_NumberOfDays && Live() && coop::sky_sync::g_Cap.load(std::memory_order_acquire)) {
                        char text[coop::sky_rules::TableSize + 1], skyLine[coop::sky_rules::TableSize + 24];
                        coop::sky_rules::ToText(sky, text);
                        const int skyLen = std::snprintf(skyLine, sizeof(skyLine), "SKY %d %s\n", sky.m_Day, text);
                        sky.m_Day = -1;
                        if (!SendAll(s_Fd, skyLine, static_cast<std::size_t>(skyLen)))
                            Disconnect("echec d'envoi");
                    }
                }

                /*
                 * Etat complet : ~5 s apres l'entree en jeu (ou apres une reconnexion en
                 * jeu), on demande au serveur tout ce qu'il sait et on lui renvoie nos
                 * drapeaux partages. Avant l'entree en jeu ce serait perdu : le chargement
                 * de la sauvegarde ecrase les drapeaux.
                 */
                static std::uint32_t inGameTicks = 0;
                static int stateFd = -1;
                static std::uint64_t stateStageRevision = 0;
                /* « Monde pret » : l'acteur du joueur est dans la liste des acteurs et actif.
                   Faux pendant un chargement, y compris apres un Game Over : l'etat est
                   alors redemande une fois le monde recharge. */
                const bool worldReady = inGame && coop::game::IsWorldReady();
                inGameTicks = worldReady ? inGameTicks + 1 : 0;
                static bool freshWorld = true; /* geladen sinds de vorige STATE : het spel zette alles zelf terug */
                static std::uint64_t notReadyAt = 0;
                if (worldReady)
                    notReadyAt = 0;
                else if (notReadyAt == 0)
                    notReadyAt = coop::clock::NowUs();
                else
                    freshWorld |= coop::clock::NowUs() - notReadyAt > 1000000; /* korter is geen laadscherm */
                const bool shared = coop::worlds::Shared();
                if (!worldReady || !Live() || !shared)
                    stateFd = -1;
                /* Eerst melden dat de Koroks hier op nul staan, dan pas vragen wat de server weet. */
                for (int kind = 0; kind < coop::korok_reset::KindCount; kind++) {
                    const auto ready = coop::korok_reset::g_Ready[kind].load(std::memory_order_acquire);
                    if (!worldReady || !Live() || ready == 0 || ready == s_KorokTold[kind])
                        continue;
                    char line[16];
                    std::snprintf(line, sizeof(line), "%s %08x\n", kind == coop::korok_reset::Koroks ? "KRSD" : "OLFD", static_cast<unsigned>(ready));
                    if (SendAll(s_Fd, line, std::strlen(line))) {
                        s_KorokTold[kind] = ready;
                        if (stateFd == s_Fd)
                            coop::flags::g_StateRequested.store(true);
                    } else {
                        Disconnect("echec d'envoi");
                    }
                }
                const bool again = worldReady && Live() && stateFd == s_Fd && coop::flags::g_StateRequested.exchange(false);
                const bool newStage = shared && canSendSpatial && stateStageRevision != spatialStage.m_Revision;
                if (again || (shared && worldReady && Live() && (stateFd != s_Fd || newStage)
                              && inGameTicks >= 30 && coop::session::g_LocalId != 0)) {
                    stateFd = s_Fd;
                    stateStageRevision = canSendSpatial ? spatialStage.m_Revision : 0;
                    if (SendAll(s_Fd, freshWorld ? "FRSH\nSTATE\n" : "STATE\n", freshWorld ? 11 : 6)) {
                        freshWorld = false;
                        coop::flags::g_ResyncDone.store(false, std::memory_order_relaxed);
                        coop::flags::g_ResyncRequested.store(true);
                        Logging.Log("[botw-coop] net: volledige status gevraagd aan de server");
                    } else {
                        Disconnect("echec d'envoi");
                    }
                }

                MaybeFastStep(5);

                /* Drapeaux changes chez nous : jusqu'a 64 par tick, en un seul envoi. */
                if (Live()) {
                    static char flagBuf[64 * 24];
                    std::size_t used = 0;
                    coop::flags::Change c {};
                    if (coop::worlds::Apart())
                        while (coop::flags::g_Outgoing.Pop(c)) { } /* van een save die er niet bij hoort */
                    const bool all = coop::flags::g_ResyncDone.load(std::memory_order_acquire); /* voor het leeghalen */
                    int sent = 0;
                    for (int n = 0; shared && n < 64 && coop::flags::g_Outgoing.Pop(c); n++, sent++)
                        if (c.m_Value == coop::flags::Change_MoonReal || c.m_Value == coop::flags::Change_MoonDone)
                            used += static_cast<std::size_t>(std::snprintf(flagBuf + used, sizeof(flagBuf) - used, "MOON %d\n",
                                c.m_Value == coop::flags::Change_MoonReal ? 2 : 3));
                        else
                            used += static_cast<std::size_t>(std::snprintf(flagBuf + used, sizeof(flagBuf) - used,
                            c.m_Value == coop::flags::Change_Set ? "FLAG %08x 1\n"
                                : c.m_Value == coop::flags::Change_Live ? "FLAGL %08x 1\n"
                                : c.m_Value == coop::flags::Change_MoonSet ? "FLAGR %08x 1\n" : "FLAGR %08x 0\n",
                            c.m_Hash));
                    if (all && shared && sent < 64) {
                        coop::flags::g_ResyncDone.store(false, std::memory_order_relaxed);
                        if (coop::worlds::Known())
                            used += static_cast<std::size_t>(std::snprintf(flagBuf + used, sizeof(flagBuf) - used, "WRLE\n"));
                    }
                    coop::enemy_life::LifeMsg life;
                    for (int n = 0; n < 16 && used + 40 < sizeof(flagBuf) && coop::enemy_life::g_Outgoing.Pop(life); n++) {
                        if (!canSendSpatial || life.m_StageRevision != spatialStage.m_Revision)
                            continue;
                        used += static_cast<std::size_t>(s_LifeCap && life.m_Before != 0
                            ? std::snprintf(flagBuf + used, sizeof(flagBuf) - used, "LIFE %08x %u %u\n", life.m_Hash, life.m_Value, life.m_Before)
                            : std::snprintf(flagBuf + used, sizeof(flagBuf) - used, "LIFE %08x %u\n", life.m_Hash, life.m_Value));
                    }
                    if (used > 0 && !SendAll(s_Fd, flagBuf, used))
                        Disconnect("echec d'envoi");
                }
                static bool haltSent = false; /* de server begint bij elke verbinding met "bezig" */
                if (!Live()) {
                    haltSent = false;
                    /* Zonder verbinding niet bewaren : na het herverbinden kreeg de partner anders seconden oude plaatsen. */
                    coop::enemy_life::PosMsg stale;
                    for (int n = 0; n < 256 && coop::enemy_life::g_PosOutgoing.Pop(stale); n++) { }
                    coop::enemy_life::SeqMsg staleSeq; /* de server zou een oude aanval als nieuw zien */
                    for (int n = 0; n < 256 && coop::enemy_life::g_SeqOutgoing.Pop(staleSeq); n++) { }
                }
                if (Live()) {
                    /* Menu, tussenfilm of game over : de server geeft onze vijanden aan een speler die wel bezig is. */
                    if (const bool halted = coop::enemy_life::WorldStopped(); halted != haltSent) {
                        if (SendAll(s_Fd, halted ? "EHLT 1\n" : "EHLT 0\n", 7))
                            haltSent = halted;
                        else
                            Disconnect("echec d'envoi");
                    }
                }
                if (Live()) {
                    /* Positions d'ennemis : au plus 12 par passe (~200 octets chacune). */
                    static char posBuf[12 * 256];
                    std::size_t used = 0;
                    coop::enemy_life::PosMsg pm;
                    for (int n = 0; n < 12 && coop::enemy_life::g_PosOutgoing.Pop(pm); n++) {
                        if (!canSendSpatial || pm.m_StageRevision != spatialStage.m_Revision)
                            continue;
                        if (pm.m_DistOnly) {
                            used += static_cast<std::size_t>(std::snprintf(posBuf + used, sizeof(posBuf) - used,
                                "EDST %08x %.2f\n", pm.m_Hash, static_cast<double>(pm.m_Dist)));
                            continue;
                        }
                        const float* m = pm.m_Mtx;
                        used += static_cast<std::size_t>(std::snprintf(posBuf + used, sizeof(posBuf) - used,
                            "EMTX %08x %.2f %.5f %.5f %.5f %.3f %.5f %.5f %.5f %.3f %.5f %.5f %.5f %.3f\n", pm.m_Hash, static_cast<double>(pm.m_Dist),
                            static_cast<double>(m[0]), static_cast<double>(m[1]), static_cast<double>(m[2]), static_cast<double>(m[3]),
                            static_cast<double>(m[4]), static_cast<double>(m[5]), static_cast<double>(m[6]), static_cast<double>(m[7]),
                            static_cast<double>(m[8]), static_cast<double>(m[9]), static_cast<double>(m[10]), static_cast<double>(m[11])));
                    }
                    /* Animations d'ennemis (EAS) : au plus 8 par passe. */
                    coop::enemy_life::SeqMsg sm;
                    for (int n = 0; n < 8 && used + 80 < sizeof(posBuf) && coop::enemy_life::g_SeqOutgoing.Pop(sm); n++) {
                        if (!canSendSpatial || sm.m_StageRevision != spatialStage.m_Revision)
                            continue;
                        used += static_cast<std::size_t>(sm.m_Want
                            ? std::snprintf(posBuf + used, sizeof(posBuf) - used, "EWNT %08x %s %d %d\n", sm.m_Hash, sm.m_Name, sm.m_Slot, sm.m_Boss)
                            : std::snprintf(posBuf + used, sizeof(posBuf) - used, "EAS %08x %s %d\n", sm.m_Hash, sm.m_Name, sm.m_Slot));
                    }
                    /* Cinematiques demarrees chez nous (DEMO). */
                    coop::cutscene::Demo dm;
                    /* Blijven liggen zonder verbinding : na het herverbinden geen oud filmpje of gesprek meer melden. */
                    constexpr std::uint64_t EventMaxAgeMs = 10000;
                    for (int n = 0; n < 4 && used + 112 < sizeof(posBuf) && coop::cutscene::g_Outgoing.Pop(dm); n++) {
                        if (coop::clock::NowMs() - dm.m_Ms > EventMaxAgeMs)
                            continue;
                        used += static_cast<std::size_t>(std::snprintf(posBuf + used, sizeof(posBuf) - used,
                            "DEMO %s %s\n", dm.m_Event, dm.m_Entry[0] ? dm.m_Entry : dm.m_Event));
                    }
                    /* Conversations de PNJ engagees chez nous (TALK, facultatif : un ancien module l'ignore). */
                    for (int n = 0; n < 4 && used + 112 < sizeof(posBuf) && coop::dialogue::g_Outgoing.Pop(dm); n++) {
                        if (coop::clock::NowMs() - dm.m_Ms > EventMaxAgeMs)
                            continue;
                        used += static_cast<std::size_t>(std::snprintf(posBuf + used, sizeof(posBuf) - used,
                            "TALK %s %s\n", dm.m_Event, dm.m_Entry));
                    }
                    if (used + 128 < sizeof(posBuf))
                        used += static_cast<std::size_t>(coop::minigame::TakeLines(posBuf + used, 128));
                    static std::uint64_t lastDialogueSent = 0;
                    coop::dialogue::Line cue;
                    if (canSendSpatial && used + 303 < sizeof(posBuf) && coop::dialogue::g_LocalLine.TryLoad(cue) &&
                        cue.m_Page != 0 && cue.m_Stage == spatialStage.m_Revision && cue.m_SeenAt > lastDialogueSent) {
                        used += static_cast<std::size_t>(std::snprintf(posBuf + used, sizeof(posBuf) - used,
                            "TLINE %u %u %s %s %s\n", cue.m_Conversation, cue.m_Page,
                            cue.m_Bank[0] ? cue.m_Bank : "-", cue.m_Label[0] ? cue.m_Label : "-", spatialStage.m_Key));
                        if (s_DialogueReadCap && cue.m_Label[0] != '\0' && cue.m_Reveal != coop::dialogue::RevealUnknown)
                            used += static_cast<std::size_t>(std::snprintf(posBuf + used, sizeof(posBuf) - used,
                                "TREAD %u %u %d %s\n", cue.m_Conversation, cue.m_Page, cue.m_Reveal, spatialStage.m_Key));
                        lastDialogueSent = cue.m_SeenAt;
                    }
                    /* Inclinaison des Creatures divines (DROT). */
                    coop::beast_rotate::Msg bm;
                    for (int n = 0; n < 4 && used + 48 < sizeof(posBuf) && coop::beast_rotate::g_Outgoing.Pop(bm); n++)
                        used += static_cast<std::size_t>(bm.m_Mask >= 0
                            ? std::snprintf(posBuf + used, sizeof(posBuf) - used, "DROT %08x %.5f %x\n", bm.m_Hash,
                                  static_cast<double>(bm.m_Angle), static_cast<unsigned>(bm.m_Mask))
                            : std::snprintf(posBuf + used, sizeof(posBuf) - used, "DROT %08x %.5f\n", bm.m_Hash,
                                  static_cast<double>(bm.m_Angle)));
                    if (used > 0 && !SendAll(s_Fd, posBuf, used))
                        Disconnect("echec d'envoi");
                }

                Mark(6);
                Receive();
                Mark(7);

                if (tick % StatusEveryTicks == 0) {
                    const auto& rw = coop::session::g_RemoteWorld;
                    Logging.Log("[botw-coop] wereld: %s beheerders=%d tijd=%.3f stap=%.5f dagen=%d maan=%.1f weer=%d klimaat=%d | ontvangen van J%d: tijd=%.3f dagen=%d weer=%d klimaat=%d (%lu upd)",
                        hasWorld ? "ok" : "niet beschikbaar", world.m_NumMgrs,
                        static_cast<double>(world.m_Time), static_cast<double>(world.m_TimeStep),
                        world.m_NumberOfDays, static_cast<double>(world.m_BloodMoonTimer), world.m_Weather, world.m_Climate,
                        rw.m_FromId.load(), static_cast<double>(rw.m_Time.load()), rw.m_NumberOfDays.load(),
                        rw.m_Weather.load(), rw.m_Climate.load(), rw.m_Updates.load());
#ifdef COOP_TEST_CLIMATE
                    /* Essai : champs entiers du gestionnaire du monde autour de +0x780 (climat ?). */
                    if (hasWorld && coop::game::CanReadMemory(world.m_WorldMgr + 0x760, 0x60)) {
                        const auto* v = reinterpret_cast<const std::int32_t*>(world.m_WorldMgr + 0x760);
                        Logging.Log("[botw-coop] test klimaat : +0x760.. %d %d %d %d %d %d %d %d | +0x780.. %d %d %d %d %d %d %d %d | +0x7a0.. %d %d %d %d %d %d %d %d",
                            v[0], v[1], v[2], v[3], v[4], v[5], v[6], v[7], v[8], v[9], v[10], v[11], v[12], v[13], v[14], v[15],
                            v[16], v[17], v[18], v[19], v[20], v[21], v[22], v[23]);
                    }
#endif
                }

                if (tick % StatusEveryTicks == 0) {
                    Logging.Log("[botw-coop] net tempo: tussenstappen=%lu waarvan verzonden=%lu werk per tick=%lu ms | delen %lu %lu %lu %lu %lu %lu ontvangen %lu",
                        s_FastSteps, s_FastSent, s_WorkMs / StatusEveryTicks, s_SecMs[1] / StatusEveryTicks, s_SecMs[2] / StatusEveryTicks,
                        s_SecMs[3] / StatusEveryTicks, s_SecMs[4] / StatusEveryTicks, s_SecMs[5] / StatusEveryTicks, s_SecMs[6] / StatusEveryTicks, s_SecMs[7] / StatusEveryTicks);
                    static std::uint64_t lastMs = 0, lastSent = 0, lastGot = 0;
                    const std::uint64_t nowMs = coop::clock::NowMs(), got = coop::session::g_Remote.Updates();
                    const double secs = lastMs != 0 && nowMs > lastMs ? static_cast<double>(nowMs - lastMs) / 1000.0 : 0.0;
                    Logging.Log("[botw-coop] net tempo 2: poses verzonden=%.1f/s ontvangen=%.1f/s | lezen via %s: %.0f/s, gemiddeld %lu us, max %lu us | interpolatie %.0f ms",
                        secs > 0.0 ? static_cast<double>(s_Sent - lastSent) / secs : 0.0,
                        secs > 0.0 ? static_cast<double>(got - lastGot) / secs : 0.0, s_FastRecv ? "recvfrom" : "poll",
                        secs > 0.0 ? static_cast<double>(s_RecvCalls) / secs : 0.0, s_RecvCalls != 0 ? s_RecvUs / s_RecvCalls : 0,
                        s_RecvMaxUs, static_cast<double>(coop::session::g_InterpDelayMs.load(std::memory_order_relaxed)));
                    lastMs = nowMs;
                    lastSent = s_Sent;
                    lastGot = got;
                    s_RecvCalls = s_RecvUs = s_RecvMaxUs = 0;
                    for (auto& v : s_SecMs) v = 0;
                    s_FastSteps = s_FastSent = s_WorkMs = 0;
                }
                if (tick % StatusEveryTicks == 0) {
                    const auto& remote = coop::session::g_Remote;
                    const auto& rm = remote.LastUnsafe().m_Mtx;
                    Logging.Log("[botw-coop] coop: ik=J%d %s %s pos=(%.2f, %.2f, %.2f) voor=(%.2f, %.2f) verzonden=%lu | partner=J%d actief=%d pos=(%.2f, %.2f, %.2f) voor=(%.2f, %.2f) ontvangen=%lu",
                        coop::session::g_LocalId.load(), Live() ? "verbonden" : s_Fd >= 0 ? "wacht" : "offline", inGame ? "in het spel" : "buiten het spel",
                        static_cast<double>(st.m_Pos[0]), static_cast<double>(st.m_Pos[1]), static_cast<double>(st.m_Pos[2]),
                        static_cast<double>(mtx[2]), static_cast<double>(mtx[10]), s_Sent,
                        remote.Id(), remote.IsActive() ? 1 : 0,
                        static_cast<double>(rm[3]), static_cast<double>(rm[7]), static_cast<double>(rm[11]),
                        static_cast<double>(rm[2]), static_cast<double>(rm[10]),
                        remote.Updates());
                }
#endif

#if defined(COOP_TEST_RUTA) && defined(COOP_REMOTE_PAD)
                /* Garder le reste du protocole à 10 Hz. Seul l'observateur local lit et écrit plus souvent. */
                if (coop::ruta_telemetry::g_Enabled.load(std::memory_order_relaxed)) {
                    static std::uint64_t lastRutaUs = 0;
                    for (unsigned step = 0; step < TickMs / 10; ++step) {
                        SleepMs(10);
                        Receive();
                        if (!Live() || !coop::ruta_telemetry::g_Enabled.load(std::memory_order_relaxed))
                            break;
                        coop::ruta_telemetry::Packet packet;
                        if (coop::ruta_telemetry::g_Latest.TryLoad(packet) && packet.m_Us > lastRutaUs
                                && packet.m_Size > 0 && packet.m_Size <= sizeof(packet.m_Text)) {
                            lastRutaUs = packet.m_Us;
                            if (!SendAll(s_Fd, packet.m_Text, packet.m_Size))
                                Disconnect("echec d'envoi Ruta");
                        }
                    }
                    continue;
                }
#endif
                /* Reste du tick : pas fixe de 100 ms depuis son debut (le travail du tick compte),
                   avec des envois rapides de la pose entre deux. */
                s_WorkMs += coop::clock::NowMs() - tickStartMs;
                if (coop::clock::NowMs() - tickStartMs >= TickMs)
                    SleepMs(2); /* tick al vol : toch even ruimte laten */
                for (;;) {
                    const std::uint64_t now = coop::clock::NowMs();
                    const std::uint64_t end = tickStartMs + TickMs;
                    if (now >= end || now < tickStartMs)
                        break;
                    SleepMs(static_cast<std::int64_t>(end - now < StepMs() ? end - now : StepMs()));
                    if (coop::clock::NowMs() + 5 < end)
                        FastStep(true);
                }
            }
        }

    }

    void Start() {
        if (!ResolveAll()) {
            Logging.Log("[botw-coop] net: netwerk uitgeschakeld (symbolen ontbreken)");
            return;
        }

        const std::uint32_t rc = s_Api.m_CreateThread(s_ThreadStorage, ThreadMain, nullptr,
            s_ThreadStack, ThreadStackSize, 16);
        if (rc != 0) {
            Logging.Log("[botw-coop] net: CreateThread -> 0x%x, netwerk uitgeschakeld", rc);
            return;
        }

        s_Api.m_StartThread(s_ThreadStorage);
    }

}

namespace coop::net_probe {

    PlayerName PlainName(int id) {
        PlayerName n {};
        const auto hex = [](char ch) -> int {
            if (ch >= '0' && ch <= '9') return ch - '0';
            if (ch >= 'a' && ch <= 'f') return ch - 'a' + 10;
            if (ch >= 'A' && ch <= 'F') return ch - 'A' + 10;
            return -1;
        };
        coop::players::Info info;
        const bool own = id != 0 && id == coop::session::g_LocalId;
        if (const char* nick = own ? coop::config::g_NicknameHex : info.m_Nick; (own || coop::players::g_Table.Find(id, info)) && nick[0] != '\0') {
            std::size_t o = 0;
            for (std::size_t i = 0; nick[i] != '\0' && nick[i + 1] != '\0' && o + 1 < sizeof(n.c); i += 2) {
                const int hi = hex(nick[i]), lo = hex(nick[i + 1]);
                if (hi < 0 || lo < 0)
                    break;
                n.c[o++] = static_cast<char>(hi * 16 + lo);
            }
            n.c[o] = '\0';
            if (o > 0)
                return n;
        }
        std::snprintf(n.c, sizeof(n.c), Tr("Speler %d", "Player %d"), own && coop::players::g_Table.Own() > 0 ? coop::players::g_Table.Own() : info.m_Number > 0 ? info.m_Number : id);
        return n;
    }

    PlayerName Name(int id) {
        const PlayerName plain = PlainName(id);
        const int number = coop::players::Many() ? coop::players::g_Table.NumberOf(id) : 0;
        if (number == 0)
            return plain;
        PlayerName n {};
        const int at = std::snprintf(n.c, sizeof(n.c), "P%d ", number);
        std::size_t length = ::strnlen(plain.c, sizeof(n.c) - 1 - static_cast<std::size_t>(at));
        while (length > 0 && (static_cast<unsigned char>(plain.c[length]) & 0xc0u) == 0x80u)
            length--; /* niet midden in een teken van UTF-8 */
        std::memcpy(n.c + at, plain.c, length);
        return n;
    }

    PlayerName ShortName(int id, int chars) {
        PlayerName n = Name(id);
        for (char* p = n.c; *p != '\0'; ++p)
            if ((static_cast<unsigned char>(*p) & 0xC0) != 0x80 && chars-- == 0) {
                *p = '\0';
                break;
            }
        return n;
    }

    bool Online(int id) {
        coop::players::Info info;
        return id > 0 && (coop::session::g_Remote.Id() == id || coop::players::g_Table.Find(id, info));
    }

}
