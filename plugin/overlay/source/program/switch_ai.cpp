#include "switch_ai.hpp"

#include "clock.hpp"
#include "config.hpp"
#include "game.hpp"
#include "players.hpp"
#include "player_rows.hpp"
#include "puzzle_names.hpp"
#include "session.hpp"

#include "lib.hpp"
#include <lib/log/logger_mgr.hpp>

#include <array>
#include <cstring>

/* Voir switch_ai.hpp. */
namespace coop::switch_ai {

    namespace {
        constexpr float         Radius = 60.0f;
        constexpr float         TargetRadius = 120.0f; /* distance de tir au canon a Bareeda Naag (008) */
        constexpr char          TargetName[] = "DgnObj_SwitchTarget_A";
        constexpr int           ScanEvery = 2;
        constexpr std::uint64_t SettleFrames = 60;    /* rien d'annonce ni d'applique 2 s apres la premiere vue */
        constexpr std::uint64_t EchoFrames = 300;     /* etat applique pour l'autre : pas renvoye pendant 10 s */
        constexpr std::uint64_t PendingFrames = 150;  /* demande gardee 5 s (interrupteur pas encore charge) */
        constexpr std::uint64_t ResendEvery = 150;    /* rappel de notre dernier changement (arrivee tardive) */
        constexpr std::uint64_t WaterRefreshFrames = 8;
        constexpr std::uint64_t TiltSettleFrames = 60;
        constexpr std::uint32_t HalfTurnSwitchHash = 0x0a13e455;
        constexpr std::uint32_t HalfTurnMarkerHash = 0xc4ca2bdb;
        constexpr int HalfTurnUnseen = -2;
        constexpr int HalfTurnMoving = -1;
        constexpr std::uint64_t HalfTurnRetryFrames = 300;
        int s_HalfTurnPhase = HalfTurnUnseen;

        struct QuarterTurnSwitch {
            std::uint32_t m_Hash;
            float m_PivotX, m_PivotZ;
            float m_StartX, m_StartZ; /* position du cristal avant la premiere frappe, relative au pivot */
            float m_Direction;
            std::uint64_t m_ReplaySpacing = TiltSettleFrames;
        };
        /* Couples SwitchTilt / DungeonRotateTagInOrder a 90 degres (cartes 011 et 035 de BOTW 1.9.0).
           En 011 le premier tour lance Demo024_0 / NoSignalWait120. Chaque roue du 035 a son propre groupe. */
        constexpr QuarterTurnSwitch QuarterTurnSwitches[] = {
            { 0x5a502b88, -16.0f, -16.0f, 4.0f, 4.0f, -1.0f, 130 },
            { 0xc24906d5, 10.0f, 2.0f, 0.0f, 2.0f, 1.0f },
            { 0x990ea199, -20.0f, 12.0f, 0.0f, 2.0f, 1.0f },
            { 0xf07f6457, -20.0f, -18.0f, 0.0f, 2.0f, 1.0f },
            { 0xc839c206, 0.0f, -8.0f, 0.0f, 2.0f, 1.0f },
            { 0xd122f347, 10.0f, -18.0f, 2.0f, 0.0f, 1.0f },
            { 0xd894bf6c, 20.0f, 12.0f, -2.0f, 0.0f, 1.0f },
        };

        /* Noms exacts (cartes Pack/Dungeon*.pack, IA verifiees : SwitchHit.baiprog, SwitchHitOnce, SwitchTimer,
           SwitchTimeLimited ; SwitchTilt et DgnObj_SwitchTarget_A utilisent SwitchHit / SwitchHitOnce). */
        bool Watched(const char* n) {
            static constexpr const char* Names[] = { "SwitchHit", "SwitchHitOnce", "SwitchTilt", "SwitchTimer", "SwitchTimeLimited",
                TargetName };
            for (const char* x : Names)
                if (std::strcmp(n, x) == 0)
                    return true;
            return coop::puzzle_names::IsLever(n);
        }

        /* Essai ca2 (sanctuaire 061) : SwitchTimer bascule tout seul, en boucle, chez chacun. Partager ses bascules dans
           les deux sens faisait un va-et-vient sans fin (J1 annonce Off, J2 l'applique puis annonce On...). Pour ces
           minuteries autonomes, seul le meneur (Leader) annonce ; l'autre se cale sur lui et n'annonce jamais. */
        bool Autonomous(const char* n) { return std::strcmp(n, "SwitchTimer") == 0; }

        /* Un enregistrement par interrupteur vu (HashId). Il survit a l'eloignement et aux chargements (m_Actor remis a
           0) : un etat change ici reste rappele a l'autre meme loin de l'interrupteur (arrivee tardive, relecture
           Gemini 4), et sa version reste connue. */
        struct Tracked {
            std::uint32_t  m_Hash = 0;          /* 0 : libre */
            std::uintptr_t m_Actor = 0;         /* 0 : pas charge pres de nous en ce moment */
            bool           m_Autonomous = false;
            bool           m_Pulse = false;
            bool           m_Lever = false;     /* puzzle_names::IsLever */
#ifdef COOP_TEST_KIT
            int            m_TestOn = -1;
            std::uint64_t  m_TestAt = 0;        /* dan de eindplaats melden (kanonproef.sh) */
#endif
            coop::session::SpatialScope m_PulseScope;
            PulseHold      m_Hold;
            bool           m_Held = false;      /* nu aan door de partner */
            float          m_Pos[3] = {};
            int            m_On = -1;
            std::uint32_t  m_Ver = 0;           /* version de l'etat connu (Msg::m_Ver) */
            bool           m_LocalOwned = false; /* version ecrite ici : rappelee toutes les 5 s */
            std::uint64_t  m_Since = 0;         /* image du (re)rattachement a un acteur */
            std::uint64_t  m_RemoteUntil = 0;   /* changement vers m_Expect attendu (applique pour l'autre) : non annonce */
            int            m_Expect = -1;
            int            m_Restore = -1;      /* etat versionne a remettre apres un rechargement */
            std::uint64_t  m_LastSend = 0;
            std::uint64_t  m_LastUse = 0;
            bool           m_Seen = false;
            const QuarterTurnSwitch* m_Rotation = nullptr;
            int            m_QuarterTurn = -1;
            std::uint64_t  m_NextQuarterTurn = 0;

            std::uint32_t RotationMask() const {
                if (m_Rotation != nullptr)
                    return 3;
                return m_Hash == HalfTurnSwitchHash ? 1 : 0;
            }
        };
        constexpr int MaxTracked = 64;
        Tracked s_Tracked[MaxTracked];

        constexpr int MaxPending = 32;
        Msg s_Pending[MaxPending];

        struct WaterTimer {
            std::uintptr_t m_Actor = 0;
            std::uint64_t m_LastLocalOn = 0;
            std::uint64_t m_RemoteUntil = 0;
            std::uint64_t m_LastSend = 0;
            std::uint32_t m_Version = 0;
            bool m_AppliedRemote = false;
            bool m_LastSentOn = false;
            bool m_Seen = false;
        };
        WaterTimer s_Water;

        std::uint64_t s_Frames = 0;
        coop::session::SpatialScope s_Scope;
        float s_PlayerPos[3] = {};
        bool s_TableFull = false;
        int s_Logs = 0;
        int s_AutoLogs = 0;

        /* Rucco Maag (016) : chaque cristal commande le meme axe des deux cubes.
           Une frappe peut changer deux cristaux mais ne faire tourner les cubes qu'une fois. */
        constexpr std::uint32_t CubeRotationHash = 0x0f795c3a;
        constexpr std::array<std::uint32_t, 3> CubeSwitches { 0x61655ded, 0x787e6cac, 0x9fc641ab }; /* X, Y, Z */
        constexpr int CubeStartPose = 2;
        constexpr int CubePoseCount = 36; /* paires d'axes signes, dont 24 perpendiculaires */
        constexpr std::uint32_t CubePoseMask = 0x3f;
        struct CubePart {
            std::uintptr_t m_Actor = 0;
            float m_Pos[3] = {};
        };
        std::array<CubePart, CubeSwitches.size()> s_CubeParts;
        struct CubeSync {
            std::uint32_t m_Version = 0;
            std::uint64_t m_LastSend = 0;
            std::uint64_t m_ReadySince = 0;
            std::uint64_t m_SampleSince = 0;
            std::uint64_t m_NextTurn = 0;
            int m_Sample = -1;
            int m_Observed = CubeStartPose;
            bool m_Restore = false;
        };
        CubeSync s_Cube;

        bool Log() { return s_Logs++ < 120; }
        /* Les minuteries autonomes basculent sans cesse : peu de lignes, pour ne pas epuiser le journal (essai ca3). */
        bool Log(const Tracked& t) { return t.m_Autonomous ? s_AutoLogs++ < 8 : Log(); }

        float Dist2(const float a[3], const float b[3]) {
            const float dx = a[0] - b[0], dy = a[1] - b[1], dz = a[2] - b[2];
            return dx * dx + dy * dy + dz * dz;
        }

        /* Minuterie autonome : seul le plus petit numero des joueurs presents annonce (relecture Codex : le relais
           donne le plus petit numero libre, les deux joueurs n'ont pas forcement J1). */
        bool Leader() {
            const int id = coop::session::g_LocalId;
            if (id <= 0)
                return false;
            const bool many = coop::players::Many();
            if (!many && !coop::session::g_Remote.IsActive())
                return true;
            const int other = many ? coop::players::LowestHere(0, coop::game::ReadLoadedStage().m_Key, coop::clock::NowMs())
                                   : coop::session::g_Remote.Id();
            return other <= 0 || id < other;
        }

        /* a plus recente que b : numero plus grand, ou egal et auteur plus petit. Les deux joueurs tranchent pareil. */
        bool Newer(std::uint32_t a, std::uint32_t b) {
            if (a == 0)
                return false;
            if (b == 0)
                return true;
            const std::uint32_t na = a >> 8, nb = b >> 8;
            return na > nb || (na == nb && (a & 0xffu) < (b & 0xffu));
        }

        /* Chaque direction est un axe suivi d'un bit de signe. Les positions des cristaux Y (+X)
           et Z (+Y) donnent les deux premiers axes du cube, le cristal X (-Y) confirme la mesure. */
        int CubeFace(const float pos[3]) {
            const float relative[] { pos[0], pos[1] - 9.5f, pos[2] - 12.0f };
            for (int face = 0; face < 6; ++face) {
                float distance = 0;
                for (int component = 0; component < 3; ++component) {
                    const int expected = component == face / 2 ? ((face & 1) != 0 ? -1 : 1) : 0;
                    const float delta = relative[component] - static_cast<float>(expected);
                    distance += delta * delta;
                }
                if (distance < 0.04f * 0.04f)
                    return face;
            }
            return -1;
        }

        bool ValidCubePose(int pose) {
            return pose >= 0 && pose < CubePoseCount && pose / 12 != (pose % 6) / 2;
        }

        int TurnCube(int pose, int axis) {
            const int x = pose / 6;
            const int y = pose % 6;
            const int ax = x / 2, ay = y / 2;
            const int crossSign = (ay - ax + 3) % 3 == 1 ? 0 : 1;
            const int z = 2 * (3 - ax - ay) + ((x ^ y ^ crossSign) & 1);
            if (axis == 0)
                return x * 6 + z;
            if (axis == 1)
                return (z ^ 1) * 6 + y;
            return y * 6 + (x ^ 1);
        }

        /* Cherche la premiere rotation d'un chemin minimal. Les arêtes sont les quarts de tour
           du jeu dans le repere du cube, dans le sens observe pour chaque cristal. */
        int NextCubeAxis(int from, int target) {
            struct Turn { int m_Pose; int m_FirstAxis; };
            std::array<Turn, CubePoseCount> queue {};
            std::array<bool, CubePoseCount> visited {};
            queue[0] = { from, -1 };
            visited[from] = true;
            int end = 1;
            for (int begin = 0; begin < end; ++begin) {
                const auto [pose, first] = queue[begin];
                for (int axis = 0; axis < 3; ++axis) {
                    const int next = TurnCube(pose, axis);
                    if (visited[next])
                        continue;
                    const int firstAxis = first >= 0 ? first : axis;
                    if (next == target)
                        return firstAxis;
                    visited[next] = true;
                    queue[end++] = { next, firstAxis };
                }
            }
            return -1;
        }

        void ResetCubeObservation() {
            s_Cube.m_ReadySince = 0;
            s_Cube.m_Sample = -1;
            s_Cube.m_Observed = CubeStartPose;
            s_Cube.m_NextTurn = 0;
            s_Cube.m_Restore = s_Cube.m_Version != 0;
        }

        void ReceiveCube(const Msg& msg) {
            const auto packedPose = (msg.m_Ver >> 8) & CubePoseMask;
            constexpr auto VersionMask = ~(CubePoseMask << 8);
            if (msg.m_On != 1 || msg.m_Ver >> 14 == 0 || !ValidCubePose(static_cast<int>(packedPose))
                || !Newer(msg.m_Ver & VersionMask, s_Cube.m_Version & VersionMask))
                return;
            s_Cube.m_Version = msg.m_Ver;
            s_Cube.m_Restore = true;
        }

        void SendCube() {
            if (g_Outgoing.Push({ CubeRotationHash, 1, s_Cube.m_Version, s_Frames, s_Scope }))
                s_Cube.m_LastSend = s_Frames;
        }

        void UpdateCube() {
            for (const CubePart& part : s_CubeParts) {
                if (part.m_Actor == 0) {
                    ResetCubeObservation();
                    return;
                }
            }
            if (s_Cube.m_ReadySince == 0)
                s_Cube.m_ReadySince = s_Frames;

            const int x = CubeFace(s_CubeParts[1].m_Pos);
            const int y = CubeFace(s_CubeParts[2].m_Pos);
            const int bottom = CubeFace(s_CubeParts[0].m_Pos);
            const int pose = x >= 0 && y >= 0 && bottom == (y ^ 1) ? x * 6 + y : -1;
            if (pose != s_Cube.m_Sample) {
                s_Cube.m_Sample = pose;
                s_Cube.m_SampleSince = s_Frames;
                return;
            }
            if (!ValidCubePose(pose) || s_Frames - s_Cube.m_SampleSince < 6
                || s_Frames - s_Cube.m_ReadySince < SettleFrames)
                return;
            if (s_Cube.m_Restore) {
                if (s_Frames < s_Cube.m_NextTurn)
                    return;
                const int target = static_cast<int>((s_Cube.m_Version >> 8) & CubePoseMask);
                if (pose == target) {
                    s_Cube.m_Observed = pose;
                    s_Cube.m_Restore = false;
                    if (Log())
                        Logging.Log("[botw-coop] kubus 016 : orientatie %d hersteld (v%u)", pose, s_Cube.m_Version >> 14);
                    return;
                }
                const int axis = NextCubeAxis(pose, target);
                if (axis >= 0) {
                    std::uintptr_t ai = 0;
                    int on = -1, off = -1;
                    const int state = coop::game::GetOnOffSwitch(s_CubeParts[axis].m_Actor, &ai, &on, &off);
                    if (state >= 0 && coop::game::SetOnOffSwitch(ai, state ? off : on)) {
                        s_Cube.m_NextTurn = s_Frames + TiltSettleFrames;
                        if (Log())
                            Logging.Log("[botw-coop] kubus 016 : as %c van %d naar %d", "XYZ"[axis], pose, target);
                    }
                }
                return;
            }
            const int id = coop::session::g_LocalId;
            if (pose != s_Cube.m_Observed && id >= 1 && id <= 255) {
                s_Cube.m_Observed = pose;
                const auto version = (s_Cube.m_Version >> 14) + 1;
                s_Cube.m_Version = (version << 14) | (static_cast<std::uint32_t>(pose) << 8) | static_cast<std::uint32_t>(id);
                SendCube();
                if (Log())
                    Logging.Log("[botw-coop] kubus 016 : orientatie %d hier, v%u", pose, version);
            }
        }

        void Send(Tracked& t, bool log) {
            Msg m;
            m.m_Hash = t.m_Hash;
            m.m_On = t.RotationMask() != 0 ? (t.m_Ver >> 8) & 1u : (t.m_On == 1 ? 1u : 0u);
            m.m_Ver = t.m_Ver;
            m.m_Frame = s_Frames;
            m.m_Scope = s_Scope;
            const bool queued = g_Outgoing.Push(m);
            if (queued)
                t.m_LastSend = s_Frames;
            if (log && Log(t))
                Logging.Log("[botw-coop] schakelaar-AI : %08x %s hier op (%.1f, %.1f, %.1f), v%u, %s", t.m_Hash, m.m_On != 0 ? "actief" : "uit",
                    static_cast<double>(t.m_Pos[0]), static_cast<double>(t.m_Pos[1]), static_cast<double>(t.m_Pos[2]), t.m_Ver >> 8,
                    queued ? "gemeld" : "VERLOREN (wachtrij vol)");
        }

        bool AnnounceRotation(Tracked& t, int phase, bool log) {
            const int id = coop::session::g_LocalId;
            if (id < 1 || id > 255)
                return false;
            /* Les bits bas du compteur donnent l'orientation. Le compteur reste monotone. */
            auto version = (t.m_Ver >> 8) + 1;
            version += (static_cast<std::uint32_t>(phase) - version) & t.RotationMask();
            t.m_Ver = (version << 8) | static_cast<std::uint32_t>(id);
            t.m_LocalOwned = true;
            Send(t, log);
            return true;
        }

        /* Le septieme mecanisme du 035 tourne de 180 degres autour de (-26, 8, 48).
           Le cristal est sur l'axe. Le generateur d'air est a 3,5 m de l'axe. */
        int ReadHalfTurn(const float pos[3]) {
            const float x = pos[0] + 26.0f, y = pos[1] - 8.0f, z = pos[2] - 48.0f;
            const float radiusSquared = y * y + z * z;
            if (x * x > 0.04f || radiusSquared < 9.0f || radiusSquared > 16.0f)
                return HalfTurnUnseen;
            for (int phase = 0; phase < 2; ++phase) {
                const float dy = y - (phase == 0 ? -3.5f : 3.5f);
                if (dy * dy + z * z <= 0.2f * 0.2f)
                    return phase;
            }
            return HalfTurnMoving;
        }

        void UpdateHalfTurn(Tracked& t) {
            const int phase = s_HalfTurnPhase;
            if (phase == HalfTurnUnseen || s_Frames - t.m_Since < SettleFrames)
                return;
            if (t.m_Restore >= 0) {
                if (phase == t.m_Restore) {
                    t.m_QuarterTurn = phase;
                    t.m_Restore = -1;
                    if (Log(t))
                        Logging.Log("[botw-coop] kanteling 035 : halve draai, fase %d hersteld (v%u)", phase, t.m_Ver >> 8);
                } else if (phase >= 0 && s_Frames >= t.m_NextQuarterTurn) {
                    std::uintptr_t ai = 0;
                    int on = -1, off = -1;
                    const int state = coop::game::GetOnOffSwitch(t.m_Actor, &ai, &on, &off);
                    if (state >= 0 && coop::game::SetOnOffSwitch(ai, state ? off : on))
                        t.m_NextQuarterTurn = s_Frames + HalfTurnRetryFrames;
                }
                return;
            }
            /* Une frappe pendant la rotation peut changer la couleur sans provoquer un autre tour.
               On annonce la destination lorsque le generateur commence vraiment a bouger. */
            if (phase >= 0)
                t.m_QuarterTurn = phase;
            const int target = phase >= 0 ? phase : (t.m_QuarterTurn ^ 1);
            if (((t.m_Ver >> 8) & 1u) == static_cast<std::uint32_t>(target))
                return;
            if (AnnounceRotation(t, target, false) && Log(t))
                Logging.Log("[botw-coop] kanteling 035 : halve draai, fase %d hier (v%u)", target, t.m_Ver >> 8);
        }

        int ReadQuarterTurn(const QuarterTurnSwitch& rotation, const float pos[3]) {
            float x = rotation.m_StartX, z = rotation.m_StartZ;
            for (int phase = 0; phase < 4; ++phase) {
                const float dx = pos[0] - (rotation.m_PivotX + x);
                const float dz = pos[2] - (rotation.m_PivotZ + z);
                if (dx * dx + dz * dz <= 0.2f * 0.2f)
                    return phase;
                const float nextX = -rotation.m_Direction * z;
                z = rotation.m_Direction * x;
                x = nextX;
            }
            return -1;
        }

        void UpdateQuarterTurn(Tracked& t, std::uintptr_t ai, int on, int off, int state) {
            const int phase = ReadQuarterTurn(*t.m_Rotation, t.m_Pos);
            const bool changed = t.m_On >= 0 && state != t.m_On;
            const bool settled = s_Frames - t.m_Since >= SettleFrames;
            t.m_On = state;

            if (t.m_Restore >= 0) {
                if (phase == t.m_Restore && state == (phase & 1)) {
                    t.m_QuarterTurn = phase;
                    t.m_Restore = -1;
                    if (Log(t))
                        Logging.Log("[botw-coop] kanteling : %08x fase %d hersteld (v%u)", t.m_Hash, phase, t.m_Ver >> 8);
                } else if (settled && phase >= 0 && s_Frames >= t.m_NextQuarterTurn && coop::game::SetOnOffSwitch(ai, state ? off : on)) {
                    t.m_NextQuarterTurn = s_Frames + t.m_Rotation->m_ReplaySpacing;
                    if (Log(t))
                        Logging.Log("[botw-coop] kanteling : %08x kwartslag vanaf fase %d naar status v%u", t.m_Hash, phase, t.m_Ver >> 8);
                }
                return;
            }

            if (t.m_QuarterTurn < 0) {
                t.m_QuarterTurn = phase;
                return;
            }
            int target = t.m_QuarterTurn;
            if (changed && ((target + 1) & 1) == state) {
                target = (target + 1) & 3;
                t.m_NextQuarterTurn = s_Frames + TiltSettleFrames;
            } else if (phase >= 0 && (phase & 1) == state && s_Frames >= t.m_NextQuarterTurn) {
                target = phase;
            }
            if (target == t.m_QuarterTurn)
                return;
            t.m_QuarterTurn = target;

            if (settled)
                AnnounceRotation(t, target, true);
        }

        /* Zie PulseHold. */
        void HoldPulse(Tracked& t, std::uintptr_t ai, int on, int state) {
            const int here = coop::game::ReadTimedSwitchInput(t.m_Actor, ai);
            if (here < 0)
                return;
            const auto now = coop::clock::NowUs();
            const bool was = t.m_Hold.m_Here;
            if (t.m_Hold.Observe(here == 1, now) && g_PulseCap.load(std::memory_order_relaxed)) {
                Msg m;
                m.m_Hash = t.m_Hash;
                m.m_On = here == 1 ? 1u : 0u;
                m.m_Frame = s_Frames;
                m.m_Scope = s_Scope;
                m.m_PulseUs = now;
                if (g_Outgoing.Push(m))
                    t.m_Hold.m_SentUs = now;
                else
                    t.m_Hold.m_Here = was; /* wachtrij vol : straks opnieuw */
            }
            const bool held = t.m_Hold.ByPartner(now) && coop::game::HoldTimedSwitch(t.m_Actor, ai, on);
            if (held && state == 0) {
                t.m_RemoteUntil = s_Frames + EchoFrames;
                t.m_Expect = 1;
            }
            if (held != t.m_Held && Log(t))
                Logging.Log("[botw-coop] schakelaar-AI : %08x %s", t.m_Hash, held ? "blijft aan, de partner staat erop" : "telt weer zelf af");
            t.m_Held = held;
        }

        void Update(Tracked& t, const coop::game::ActorInfo& info) {
            std::memcpy(t.m_Pos, info.m_Pos, sizeof(t.m_Pos));
            t.m_Seen = true;
            t.m_LastUse = s_Frames;
            if (t.m_Pulse && (t.m_PulseScope.m_PeerTrack != s_Scope.m_PeerTrack
                    || t.m_PulseScope.m_StageRevision != s_Scope.m_StageRevision)) {
                t.m_PulseScope = s_Scope;
                t.m_Ver = 0;
                t.m_Hold = {};
            }
            std::uintptr_t ai = 0;
            int on = -1, off = -1;
            const int st = coop::game::GetOnOffSwitch(info.m_Actor, &ai, &on, &off);
            if (st < 0)
                return;
#ifdef COOP_TEST_KIT
            /* De hendel zit vast aan het kanon : zijn eindplaats is de hoek. 45 graden duurt ongeveer 3 s. */
            if (t.m_Lever && st != t.m_TestOn) {
                t.m_TestOn = st;
                t.m_TestAt = s_Frames + 180;
            }
            if (t.m_TestAt != 0 && s_Frames >= t.m_TestAt) {
                t.m_TestAt = 0;
                Logging.Log("[botw-coop] test : hendel %08x stand %d, staat op (%.2f, %.2f, %.2f)", t.m_Hash, st, static_cast<double>(t.m_Pos[0]),
                    static_cast<double>(t.m_Pos[1]), static_cast<double>(t.m_Pos[2]));
            }
#endif
            if (t.m_Pulse && s_Frames - t.m_Since >= SettleFrames)
                HoldPulse(t, ai, on, st);
            if (t.m_Hash == HalfTurnSwitchHash) {
                t.m_On = st; /* la phase est resolue apres le releve du generateur */
                return;
            }
            if (t.m_Rotation != nullptr) {
                UpdateQuarterTurn(t, ai, on, off, st);
                return;
            }
            /* Rechargement : l'interrupteur revient dans son etat de depart ; on lui remet l'etat versionne, sinon un
               rappel de meme version serait refuse chez l'autre (relecture Codex 1). */
            if (t.m_Restore >= 0 && s_Frames - t.m_Since >= SettleFrames) {
                const int want = t.m_Restore;
                if (st == want) {
                    t.m_Restore = -1;
                } else if (coop::game::SetOnOffSwitch(ai, want ? on : off)) {
                    t.m_Restore = -1;
                    t.m_RemoteUntil = s_Frames + EchoFrames;
                    t.m_Expect = want;
                    if (Log(t))
                        Logging.Log("[botw-coop] schakelaar-AI : %08x herladen, teruggezet %s (v%u)", t.m_Hash, want ? "actief" : "uit", t.m_Ver >> 8);
                } else {
                    return; /* l'etat du chargement ne doit pas remplacer l'etat restaure */
                }
            }
            if (t.m_On >= 0 && st != t.m_On) {
                const int id = coop::session::g_LocalId;
                if (s_Frames - t.m_Since < SettleFrames) {
                    /* etat de depart qui se pose au chargement */
                } else if (s_Frames < t.m_RemoteUntil && st == t.m_Expect) {
                    t.m_RemoteUntil = 0; /* echo consomme : un changement suivant est bien local */
                    if (Log(t))
                        Logging.Log("[botw-coop] schakelaar-AI : %08x %s voor de partner (niet teruggestuurd)", t.m_Hash, st ? "actief" : "uit");
                } else if (t.m_Autonomous && !Leader()) {
                    /* minuterie autonome : seul le meneur annonce */
                } else if (id >= 1 && id <= 255) {
                    t.m_On = st;
                    t.m_Ver = (((t.m_Ver >> 8) + 1) << 8) | static_cast<std::uint32_t>(id);
                    t.m_LocalOwned = true;
                    t.m_RemoteUntil = 0;
                    Send(t, true);
                    return;
                }
            }
            t.m_On = st;
        }

        Tracked* Allocate() {
            Tracked* idle = nullptr; /* pas charge et pas a nous : le plus ancien part en premier */
            Tracked* any = nullptr;  /* pas charge : en dernier recours */
            for (Tracked& t : s_Tracked) {
                if (t.m_Hash == 0)
                    return &t;
                if (t.m_Actor != 0)
                    continue;
                if ((!t.m_LocalOwned || t.m_Pulse) && (idle == nullptr || t.m_LastUse < idle->m_LastUse))
                    idle = &t;
                if (any == nullptr || t.m_LastUse < any->m_LastUse)
                    any = &t;
            }
            return idle != nullptr ? idle : any;
        }

        void UpdateWaterTimer(std::uintptr_t actor) {
            if (s_Water.m_Actor != actor) {
                s_Water.m_Actor = actor;
                s_Water.m_AppliedRemote = false;
            }
            s_Water.m_Seen = true;
            std::uintptr_t ai = 0;
            int on = -1, off = -1;
            const int state = coop::game::GetOnOffSwitch(actor, &ai, &on, &off);
            if (state < 0)
                return;

            /* Rejouer l'action propage le signal jusqu'a la grille. Si notre roue a deja active la
               minuterie, le jeu local en garde la main. Un On applique ici ne repart pas en echo. */
            const bool remote = s_Frames < s_Water.m_RemoteUntil;
            if (s_Water.m_AppliedRemote || (remote && state == 0)) {
                if (state == remote || coop::game::SetOnOffSwitch(ai, remote ? on : off))
                    s_Water.m_AppliedRemote = remote;
                return;
            }
            if (state == 1)
                s_Water.m_LastLocalOn = s_Frames;
        }

        void SendWaterTimer() {
            const bool on = s_Water.m_LastLocalOn != 0 && s_Frames - s_Water.m_LastLocalOn < 2 * WaterRefreshFrames;
            const bool changed = on != s_Water.m_LastSentOn;
            if (!changed && (!on || s_Frames - s_Water.m_LastSend < WaterRefreshFrames))
                return;
            const int id = coop::session::g_LocalId;
            if (id <= 0 || id > 255)
                return;
            const auto version = s_Water.m_Version + (changed ? 1u : 0u);
            const Msg msg { WaterTimerHash, on ? 1u : 0u, (version << 8) | static_cast<std::uint32_t>(id), s_Frames, s_Scope };
            if (!g_Outgoing.Push(msg))
                return;
            s_Water.m_LastSend = s_Frames;
            s_Water.m_LastSentOn = on;
            s_Water.m_Version = version;
            if (changed && Log())
                Logging.Log("[botw-coop] wiel 026 : lokaal signaal %u", msg.m_On);
        }

        /* Alles waar OnScan naar kijkt. */
        bool Wanted(const char* name) {
            return Watched(name) || std::strcmp(name, "DgnObj_WindGenerator_A") == 0 || std::strcmp(name, "SwitchTimeLag") == 0;
        }

        bool OnScan(const coop::game::ActorInfo& info, void*) {
            if (info.m_HashId == HalfTurnMarkerHash && info.m_Name != nullptr && std::strcmp(info.m_Name, "DgnObj_WindGenerator_A") == 0)
                s_HalfTurnPhase = ReadHalfTurn(info.m_Pos);
            if (info.m_HashId == WaterTimerHash && info.m_Name != nullptr && std::strcmp(info.m_Name, "SwitchTimeLag") == 0) {
                UpdateWaterTimer(info.m_Actor);
                return false;
            }
            if (info.m_Name == nullptr || info.m_HashId == 0 || !Watched(info.m_Name))
                return false;
            for (std::size_t axis = 0; axis < CubeSwitches.size(); ++axis) {
                if (info.m_HashId == CubeSwitches[axis] && std::strcmp(info.m_Name, "SwitchTilt") == 0) {
                    if (Dist2(info.m_Pos, s_PlayerPos) <= Radius * Radius) {
                        s_CubeParts[axis].m_Actor = info.m_Actor;
                        std::memcpy(s_CubeParts[axis].m_Pos, info.m_Pos, sizeof(info.m_Pos));
                    }
                    return false; /* leur orientation commune est partagee, pas leurs etats On/Off */
                }
            }
            Tracked* mine = nullptr;
            for (Tracked& t : s_Tracked) {
                if (t.m_Hash == info.m_HashId)
                    mine = &t;
                else if (t.m_Actor == info.m_Actor)
                    t.m_Actor = 0; /* adresse reprise par un autre interrupteur */
            }
            const bool far = std::strcmp(info.m_Name, TargetName) == 0 || coop::puzzle_names::IsCannonLever(info.m_Name);
            const float radius = far ? TargetRadius : Radius;
            if (Dist2(info.m_Pos, s_PlayerPos) > radius * radius)
                return false;
            if (mine != nullptr && mine->m_Actor == info.m_Actor) {
                Update(*mine, info);
                return false;
            }
            if (mine == nullptr) {
                mine = Allocate();
                if (mine == nullptr) {
                    s_TableFull = true;
                    return false;
                }
                *mine = Tracked {};
                mine->m_Hash = info.m_HashId;
                mine->m_Autonomous = Autonomous(info.m_Name);
                mine->m_Pulse = IsTimedPulse(info.m_Name);
                mine->m_Lever = coop::puzzle_names::IsLever(info.m_Name);
                for (const QuarterTurnSwitch& rotation : QuarterTurnSwitches)
                    if (rotation.m_Hash == info.m_HashId) {
                        mine->m_Rotation = &rotation;
                        break;
                    }
            }
            /* (re)rattachement : l'etat lu pendant la pose n'est pas un changement */
            mine->m_Actor = info.m_Actor;
            mine->m_Since = s_Frames;
            mine->m_RemoteUntil = 0;
            mine->m_Hold = {};
            /* Une impulsion de la sphère, comme celle de la grille de Ruta, reste liée
               à la tentative chargée. Garder la version pour écarter les doublons. */
            mine->m_Restore = RestoreSwitchState(mine->m_Pulse, mine->m_Autonomous, mine->m_Ver,
                KnownState(mine->m_Restore, mine->m_On));
            const auto mask = mine->RotationMask();
            if (mask != 0) {
                mine->m_QuarterTurn = mask == 1 ? 0 : -1;
                mine->m_NextQuarterTurn = 0;
                mine->m_Restore = mine->m_Ver != 0 ? static_cast<int>((mine->m_Ver >> 8) & mask) : -1;
            }
            mine->m_On = -1;
            Update(*mine, info);
            return false;
        }

        void Scan() {
            for (Tracked& t : s_Tracked)
                t.m_Seen = false;
            s_Water.m_Seen = false;
            s_CubeParts = {};
            s_HalfTurnPhase = HalfTurnUnseen;
            coop::game::ForEachNamedActor(Wanted, OnScan, nullptr);
            UpdateCube();
            if (!s_Water.m_Seen) {
                s_Water.m_Actor = 0;
                s_Water.m_LastLocalOn = 0;
            }
            SendWaterTimer();
            for (Tracked& t : s_Tracked) {
                if (t.m_Actor != 0 && !t.m_Seen)
                    t.m_Actor = 0;
                if (t.m_Actor != 0 && t.m_Hash == HalfTurnSwitchHash)
                    UpdateHalfTurn(t);
            }
        }

        Tracked* FindLoaded(std::uint32_t hash) {
            for (Tracked& t : s_Tracked)
                if (t.m_Hash == hash)
                    return t.m_Actor != 0 ? &t : nullptr;
            return nullptr;
        }

        void ServePending() {
            for (Msg& p : s_Pending) {
                if (p.m_Hash == 0)
                    continue;
                Tracked* t = FindLoaded(p.m_Hash);
                if (t == nullptr)
                    continue;
                if (t->m_Pulse && p.m_Frame < t->m_Since) {
                    p = Msg {};
                    continue;
                }
                if (t->m_On < 0 || s_Frames - t->m_Since < SettleFrames)
                    continue; /* pas encore stable : la demande attend */
                const int want = p.m_On ? 1 : 0;
                if (!Newer(p.m_Ver, t->m_Ver)) {
                    /* Perimee (rappel d'un etat deja remplace, ou changement croise que l'autre perd) : ignoree. Si notre
                       version l'emporte, on la rappelle tout de suite pour que l'autre s'y range. */
                    /* Meme sans en etre l'auteur : un joueur qui a relance son jeu repart de zero et apprend ainsi la
                       version connue (relecture Codex 3). */
                    if (!t->m_Pulse && Newer(t->m_Ver, p.m_Ver) && t->m_On >= 0 && s_Frames - t->m_LastSend > 30) {
                        if (Log(*t))
                            Logging.Log("[botw-coop] schakelaar-AI : %08x v%u van de partner ouder dan de onze (v%u), terugroepen", p.m_Hash,
                                p.m_Ver >> 8, t->m_Ver >> 8);
                        Send(*t, false);
                    }
                    p = Msg {};
                    continue;
                }
                if (t->m_Pulse && t->m_Hold.Keeps(want != 0)) {
                    t->m_Ver = p.m_Ver; /* hier staat er nog iets op : blijft aan */
                    p = Msg {};
                    continue;
                }
                const auto mask = t->RotationMask();
                if (mask != 0) {
                    const auto phase = (p.m_Ver >> 8) & mask;
                    if ((phase & 1u) == p.m_On) {
                        t->m_Ver = p.m_Ver;
                        t->m_LocalOwned = false;
                        t->m_Restore = static_cast<int>(phase);
                    }
                    p = Msg {};
                    continue;
                }
                std::uintptr_t ai = 0;
                int on = -1, off = -1;
                const int st = coop::game::GetOnOffSwitch(t->m_Actor, &ai, &on, &off);
                const bool ok = st == want || (st >= 0 && coop::game::SetOnOffSwitch(ai, want ? on : off));
                if (!ok)
                    continue; /* IA illisible ou bascule refusee : la demande reste en attente (relecture Codex 2) */
                /* Version gardee seulement une fois l'etat pose. */
                t->m_Ver = p.m_Ver;
                t->m_LocalOwned = false; /* l'autre a la main sur cet interrupteur */
                t->m_Restore = -1;
                if (st == want) {
                    t->m_On = want;
                    t->m_RemoteUntil = 0;
                } else {
                    t->m_RemoteUntil = s_Frames + EchoFrames;
                    t->m_Expect = want;
                    if (Log(*t))
                        Logging.Log("[botw-coop] schakelaar-AI : %08x %s bij de partner (v%u), %s hier", p.m_Hash, want ? "actief" : "uit",
                            p.m_Ver >> 8, want ? "actief" : "uit");
                }
                p = Msg {};
            }
        }
    }

    void OnFrame() {
        s_Frames++;
        g_GameFrame.store(s_Frames, std::memory_order_relaxed);
        const bool worldReady = coop::game::IsWorldReady();
        const auto scope = worldReady ? coop::players::WorldScope(coop::game::ReadLoadedStage())
                                      : coop::session::SpatialScope {};
        if (!s_Scope.Matches(scope))
            s_Water.m_RemoteUntil = 0;
        s_Scope = scope;
        for (Msg& p : s_Pending)
            if (p.m_Hash != 0 && (!p.m_Scope.Matches(scope) || s_Frames - p.m_Frame > PendingFrames))
                p = Msg {};
        /* La file d'arrivee est toujours videe (relecture Gemini 5) : une demande remplace celle du meme interrupteur
           si elle est plus recente ; table pleine, la plus ancienne demande cede sa place. */
        Msg in;
        while (g_Incoming.Pop(in)) {
            if (!in.m_Scope.Matches(scope))
                continue;
            if (in.m_PulseUs != 0) {
                if (Tracked* t = FindLoaded(in.m_Hash); t != nullptr && t->m_Pulse && t->m_PulseScope.Matches(scope))
                    t->m_Hold.m_PartnerUs = in.m_On ? in.m_PulseUs : 0;
                continue;
            }
            if (in.m_Hash == CubeRotationHash) {
                if (coop::config::g_SwitchAiSync && s_Frames - in.m_Frame <= PendingFrames)
                    ReceiveCube(in);
                continue;
            }
            if (in.m_Hash == WaterTimerHash) {
                if (worldReady && coop::config::g_SwitchAiSync && s_Frames - in.m_Frame < WaterLeaseFrames) {
                    const bool wasOn = s_Frames < s_Water.m_RemoteUntil;
                    s_Water.m_RemoteUntil = in.m_On ? in.m_Frame + WaterLeaseFrames : 0;
                    if (wasOn != (in.m_On != 0) && Log())
                        Logging.Log("[botw-coop] wiel 026 : signaal van de partner %u", in.m_On);
                }
                continue;
            }
            if (s_Frames - in.m_Frame > PendingFrames)
                continue;
            Msg* same = nullptr;
            Msg* freeSlot = nullptr;
            Msg* oldest = nullptr;
            for (Msg& p : s_Pending) {
                if (p.m_Hash == in.m_Hash) {
                    same = &p;
                    break;
                }
                if (p.m_Hash == 0) {
                    if (freeSlot == nullptr)
                        freeSlot = &p;
                } else if (oldest == nullptr || p.m_Frame < oldest->m_Frame) {
                    oldest = &p;
                }
            }
            if (same != nullptr && !Newer(in.m_Ver, same->m_Ver))
                continue;
            Msg* slot = same != nullptr ? same : freeSlot != nullptr ? freeSlot : oldest;
            if (slot == nullptr)
                continue;
            *slot = in;
        }
        if (!worldReady) {
            ResetCubeObservation();
            s_Water.m_Actor = 0;
            s_Water.m_LastLocalOn = 0;
            s_Water.m_RemoteUntil = 0;
            for (Tracked& t : s_Tracked)
                t.m_Actor = 0; /* adresses perimees ; etats et versions gardes */
            return;
        }
        coop::game::PlayerState st;
        if (!coop::game::ReadPlayer(st) || st.m_PlayerActor == 0 || !coop::config::g_SwitchAiSync)
            return;
        std::memcpy(s_PlayerPos, st.m_Pos, sizeof(s_PlayerPos));
        /* Adresses suivies lues seulement juste apres un releve (meme regle que torches.cpp). */
        if (s_Frames % ScanEvery != 1) /* om en om met vuur en fakkels */
            return;
        Scan();
        if (s_TableFull && Log())
            Logging.Log("[botw-coop] schakelaar-AI : meer dan %d gevolgde schakelaars, de volgende worden genegeerd", MaxTracked);
        s_TableFull = false;
        ServePending();
        /* Les deux clients peuvent rappeler la version, meme si son auteur a quitte la session. */
        if (s_Cube.m_Version != 0 && s_Frames - s_Cube.m_LastSend >= ResendEvery)
            SendCube();
        /* Rappel de nos changements toutes les 5 s, deux au plus par releve (la file d'envoi tient 32 messages). */
        {
            int sent = 0;
            for (Tracked& t : s_Tracked)
                if (sent < 2 && t.m_Hash != 0
                    && MayRecall(t.m_LocalOwned, t.m_Lever, t.m_Pulse, t.RotationMask() != 0, t.m_Restore, t.m_On, t.m_Ver)
                    && s_Frames - t.m_LastSend >= ResendEvery) {
                    Send(t, false);
                    sent++;
                }
        }

#if defined(COOP_TEST_SWAI) || defined(COOP_TEST_KIT)
        {
            /* Essai (NOTES 6.35) : chaque appui bascule chez ce joueur l'interrupteur suivi le plus proche, comme une
               frappe (On <-> Off par l'IA) ; le changement doit etre annonce. Etat de chaque interrupteur toutes les 2 s. */
            static int s_Step = 0;
            const int step = g_TestStep.load(std::memory_order_acquire);
            if (step != s_Step) {
                s_Step = step;
                Tracked* best = nullptr;
                float bestD2 = 1e12f;
                for (Tracked& t : s_Tracked) {
                    const float d2 = Dist2(t.m_Pos, s_PlayerPos);
                    if (t.m_Actor != 0 && t.m_On >= 0 && d2 < bestD2) {
                        bestD2 = d2;
                        best = &t;
                    }
                }
                if (best != nullptr) {
                    std::uintptr_t ai = 0;
                    int on = -1, off = -1;
                    const int cur = coop::game::GetOnOffSwitch(best->m_Actor, &ai, &on, &off);
                    const bool ok = cur >= 0 && coop::game::SetOnOffSwitch(ai, cur ? off : on);
                    Logging.Log("[botw-coop] schakelaar-AI : TESTTOOL, %08x omgeschakeld %d -> %d %s", best->m_Hash, cur, cur ? 0 : 1,
                        ok ? "" : "GEWEIGERD");
                } else {
                    Logging.Log("[botw-coop] schakelaar-AI : TESTTOOL, geen gevolgde schakelaar");
                }
            }
#ifdef COOP_TEST_SWAI
            if (s_Frames % 60 == 0)
                for (const Tracked& t : s_Tracked)
                    if (t.m_Actor != 0) {
                        std::uintptr_t ai = 0;
                        int on = -1, off = -1;
                        const int s2 = coop::game::GetOnOffSwitch(t.m_Actor, &ai, &on, &off);
                        Logging.Log("[botw-coop] schakelaar-AI : status %08x op (%.1f, %.1f, %.1f) = %d (aan=%d uit=%d)", t.m_Hash,
                            static_cast<double>(t.m_Pos[0]), static_cast<double>(t.m_Pos[1]), static_cast<double>(t.m_Pos[2]), s2, on, off);
                    }
#endif
        }
#endif
    }

#ifdef COOP_REMOTE_PAD
    /* Meting voor kanonvuur.sh : wat voelt het Goronkanon, en schiet het ? (AI GoronCannon : +0xf4 laatste soort treffer, +0x109 kogel klaar) */
    namespace {
        HOOK_DEFINE_TRAMPOLINE(CannonHook) {
            static void Callback(std::uintptr_t self) {
                Orig(self);
                const auto hit = *reinterpret_cast<const std::int32_t*>(self + 0xf4);
                const auto ready = *reinterpret_cast<const std::uint8_t*>(self + 0x109);
                static std::uintptr_t s_Self[8] = {};
                static std::int32_t s_Hit[8] = {};
                static std::uint8_t s_Ready[8] = {};
                int i = 0;
                while (i < 7 && s_Self[i] != 0 && s_Self[i] != self)
                    i++;
                if (s_Self[i] == self && s_Hit[i] == hit && s_Ready[i] == ready)
                    return;
                s_Self[i] = self;
                s_Hit[i] = hit;
                s_Ready[i] = ready;
                const auto actor = *reinterpret_cast<const std::uintptr_t*>(self + 8);
                float m[12] = {};
                coop::game::GetActorMtx(actor, m);
                Logging.Log("[botw-coop] test : kanon op (%.1f, %.1f, %.1f), treffer %d, kogel klaar %d", static_cast<double>(m[3]), static_cast<double>(m[7]),
                    static_cast<double>(m[11]), hit, ready);
            }
        };
        HOOK_DEFINE_TRAMPOLINE(CannonFireHook) {
            static void Callback(std::uintptr_t self) {
                Logging.Log("[botw-coop] test : kanon SCHIET");
                Orig(self);
            }
        };
    }
    void InstallTest() {
        CannonHook::InstallAtOffset(0x7efc90);
        CannonFireHook::InstallAtOffset(0x7f0148);
    }
#endif

}
