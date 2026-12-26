#include "minigame_ramp.hpp"

#include "anim_state.hpp"
#include "clock.hpp"
#include "config.hpp"
#include "game.hpp"
#include "notify.hpp"
#include "warmth.hpp"
#include "warp.hpp"

#include "lib.hpp"
#include <lib/log/logger_mgr.hpp>

#include <cmath>
#include <cstring>

/* Zie minigame_ramp.hpp. */
namespace coop::minigame_ramp {

    namespace {
        using coop::config::Tr;
        using namespace coop::minigame_ramp_rules;

        constexpr std::uint64_t CreateMs = 20000, RetryMs = 500, SlowMs = 5000;
        constexpr int MaxFails = 5;

        Track s_All[MaxTracks];
        int s_Count = 0;

        struct Copy {
            std::uintptr_t m_Actor = 0;
            std::uint32_t m_Id = 0;
            bool m_Asked = false;
            std::uint64_t m_Since = 0;
        };
        const Track* s_Track = nullptr;
        Copy s_Copies[MaxPieces];
        coop::game::ActorHandle s_Handles[MaxPieces];   /* vast geheugen : het spel schrijft erin tot de acteur klaar is */
        Step s_Step = Step::Off;
        std::uint64_t s_RetryAt = 0, s_Since = 0, s_SlowSaid = 0;
        int s_Fails = 0, s_Waiting = 0;                 /* s_Waiting : zoveel stukken in de rij van het spel */
        bool s_Stood = false;                           /* heeft al eens klaar gestaan : daarna geven we hem nooit meer op */
        bool s_HasBack = false;
        float s_Back[3] = {}, s_Was[3] = {}, s_Speed = 0.0f;
        std::uint64_t s_WasMs = 0;
        std::uint64_t s_DoneAt = 0;                     /* laatste stuk dat klaar kwam */
        bool s_OnlyStart = false, s_Long = false;
        char s_Told[IdLength] = {};                     /* ontbrekende baan die al gemeld is */

        void Remove(int i) {
            Copy& c = s_Copies[i];
            if (c.m_Actor != 0) {
                if (coop::game::IsSameActor(c.m_Actor, c.m_Id))
                    coop::game::DeleteActor(c.m_Actor);
            } else if (c.m_Asked)
                coop::game::CancelActorRequest(s_Handles[i]);
            c = {};
            s_Handles[i] = {};
        }

        /* Laden : het spel ruimt zijn acteurs zelf op. */
        void Forget() {
            for (int i = 0; i < MaxPieces; i++) {
                if (s_Copies[i].m_Asked && s_Copies[i].m_Actor == 0)
                    coop::game::CancelActorRequest(s_Handles[i]);
                s_Copies[i] = {};
                s_Handles[i] = {};
            }
        }

        void Fail(int i, const char* why, std::uint64_t now) {
            s_RetryAt = now + RetryMs;
            if (s_Stood)
                Logging.Log("[botw-coop] baan : stuk %s %s, zo nog eens", s_Track->m_Piece[i].m_Actor, why);
            else
                Logging.Log("[botw-coop] baan : stuk %s %s (%d van %d)", s_Track->m_Piece[i].m_Actor, why, ++s_Fails, MaxFails);
            Remove(i);
        }

        /* true : staat er. Niet alles tegelijk vragen : zie MayAsk. */
        bool Keep(int i, std::uint64_t now) {
            Copy& c = s_Copies[i];
            const Piece& p = s_Track->m_Piece[i];
            if (c.m_Actor != 0) {
                if (coop::game::IsSameActor(c.m_Actor, c.m_Id))
                    return true;
                c.m_Actor = 0;
                c.m_Asked = false;
                Fail(i, "is weg", now);
                return false;
            }
            if (!c.m_Asked) {
                if (!MayAsk(s_Waiting) || now < s_RetryAt)
                    return false;
                s_Waiting++;
                s_Handles[i] = {};
                if (!coop::game::RequestCreateActor(p.m_Actor, p.m_Pos, s_Handles[i], true)) {
                    Fail(i, "geweigerd door het spel", now);
                    return false;
                }
                c.m_Asked = true;
                c.m_Since = now;
                return false;
            }
            if (coop::game::GetReadyActor(s_Handles[i]) != 0) {
                /* De draai zit al in de punten : elk stuk staat recht op zijn plek. */
                const float mtx[12] = { 1.0f, 0.0f, 0.0f, p.m_Pos[0], 0.0f, 1.0f, 0.0f, p.m_Pos[1], 0.0f, 0.0f, 1.0f, p.m_Pos[2] };
                c.m_Actor = coop::game::ReleaseAndWakeIceBlock(s_Handles[i], mtx);
                c.m_Id = c.m_Actor != 0 ? coop::game::GetActorId(c.m_Actor) : 0;
                s_Handles[i] = {};
                c.m_Asked = false;
                s_DoneAt = now;
                if (c.m_Actor == 0) {
                    Fail(i, "niet wakker te krijgen", now);
                    return false;
                }
                Logging.Log("[botw-coop] baan : %s staat na %lu ms (%.0f %.0f %.0f)", p.m_Actor, now - c.m_Since, static_cast<double>(p.m_Pos[0]),
                    static_cast<double>(p.m_Pos[1]), static_cast<double>(p.m_Pos[2]));
                return true;
            }
            const int status = coop::game::GetHandleStatus(s_Handles[i]);
            if (now - c.m_Since > SlowMs && now - s_SlowSaid > SlowMs) {
                s_SlowSaid = now;
                int there = 0;
                for (const Copy& k : s_Copies)
                    there += k.m_Actor != 0;
                Logging.Log("[botw-coop] baan : %s laat op zich wachten, al %lu ms, status %d, %d stukken staan er", p.m_Actor, now - c.m_Since, status, there);
            }
            if (s_Handles[i].m_Failed || status == 3 || status == 5 || now - (s_DoneAt > c.m_Since ? s_DoneAt : c.m_Since) > CreateMs)
                Fail(i, "maken mislukt", now);
            return false;
        }

#ifdef COOP_REMOTE_PAD
        /* ---- Proef : er meteen heen, zonder minigame ---- */
        enum class Test : int { Off, Travel, Wait, Play };
        Test s_Test = Test::Off;
        int s_TestOf = 0;
        std::uint64_t s_TestSince = 0, s_NextLog = 0;
        float s_Last[3] = {}, s_Top = 0.0f;
        std::uint64_t s_LastMs = 0;

        void TestStep(Test step, std::uint64_t now) {
            s_Test = step;
            s_TestSince = now;
        }

        bool PutAt(const Track& t, int point, float side, float up, const char* why) {
            const float yaw = YawAt(t, point);
            const float* p = t.m_Point[point];
            if (!coop::warp::PlaceAt(p[0] + std::cos(yaw) * side, p[1] + up, p[2] - std::sin(yaw) * side, why))
                return false;
            coop::warp::Turn(yaw);
            s_LastMs = 0;
            return true;
        }

        bool PutAtStart(const Track& t, const char* why) {
            const float s = std::sin(t.m_Yaw), c = std::cos(t.m_Yaw);
            if (!coop::warp::PlaceAt(t.m_Start[0] + s * 3.0f, t.m_Start[1] + 1.0f, t.m_Start[2] + c * 3.0f, why))
                return false;
            coop::warp::Turn(t.m_Yaw);
            s_LastMs = 0;
            return true;
        }

        void Watch(const Track& t, const float pos[3], std::uint64_t now) {
            if (s_LastMs != 0 && now > s_LastMs && now - s_LastMs < 200) {
                const float speed = Far(s_Last, pos) * 1000.0f / static_cast<float>(now - s_LastMs);
                if (speed < 60.0f && speed > s_Top)
                    s_Top = speed;
            }
            std::memcpy(s_Last, pos, sizeof(s_Last));
            s_LastMs = now;
            if (now < s_NextLog)
                return;
            s_NextLog = now + 1000;
            if (s_Top > 1.0f) {
                const int i = Nearest(t, pos);
                Logging.Log("[botw-coop] baan (proef) : punt %d van %d, %.1f m boven de bodem, snelste %.1f m/s, houding %d", i + 1, t.m_Points,
                    static_cast<double>(pos[1] - t.m_Point[i][1]), static_cast<double>(s_Top), static_cast<int>(coop::anim_state::Local()));
            }
            s_Top = 0.0f;
        }

        void RunTest(const float pos[3], std::uint64_t now) {
            const Track& t = s_All[s_TestOf];
            if (s_Test == Test::Travel) {
                if (coop::warp::IsBusy() || coop::warp::IsMovingLink())
                    return;
                if (Far(pos, t.m_Ground) < 40.0f && coop::game::IsTerrainReady(t.m_Ground)) {
                    Want(t.m_Id);
                    TestStep(Test::Wait, now);
                } else if (now - s_TestSince > 60000) {
                    Logging.Log("[botw-coop] baan (proef) : niet aangekomen bij de grond, gestopt");
                    TestStep(Test::Off, now);
                }
            } else if (s_Test == Test::Wait) {
                if (s_Step == Step::Ready && now - s_Since > 700) {
                    if (PutAtStart(t, "baan start")) {
                        coop::warmth::g_Comfort.store(true, std::memory_order_relaxed);
                        Logging.Log("[botw-coop] baan (proef) : Link staat op de start van %s", t.m_Id);
                        TestStep(Test::Play, now);
                    }
                } else if (s_Step == Step::Broken || now - s_TestSince > 60000) {
                    Logging.Log("[botw-coop] baan (proef) : de baan kwam niet, gestopt");
                    TestStep(Test::Off, now);
                    Want(nullptr);
                }
            } else if (s_Test == Test::Play && !coop::warp::IsMovingLink()) {
                Watch(t, pos, now);
                if (Fallen(t, pos) && PutAtStart(t, "baan terug"))
                    Logging.Log("[botw-coop] baan (proef) : gevallen, terug naar de start");
            }
        }
#endif
    }

    const Track* Find(const char* id) { return minigame_ramp_rules::Find(s_All, s_Count, id); }
    Step Now() { return s_Step; }
    void OnlyStart(bool only) { s_OnlyStart = only; }
    void Back(const float pos[3]) {
        std::memcpy(s_Back, pos, sizeof(s_Back));
        s_HasBack = true;
    }
    static float GapAt(const float pos[3]) { return Gap(*s_Track, pos, [](int i) { return s_Copies[i].m_Actor != 0; }); }
    bool MustWait(const float pos[3]) { return s_Track != nullptr && minigame_ramp_rules::MustWait(GapAt(pos), s_Speed); }
    bool MayGo(const float pos[3]) { return s_Track == nullptr || minigame_ramp_rules::MayGo(GapAt(pos)); }
    float Speed() { return s_Speed; }
    bool Long() { return s_Step == Step::Ready && s_Long; }

    bool Want(const char* id) {
        const Track* track = Find(id);
        if (track != s_Track) {
            for (int i = 0; i < MaxPieces; i++)
                Remove(i);
            if (s_Track != nullptr)
                Logging.Log("[botw-coop] baan : %s weg", s_Track->m_Id);
            s_Track = track;
            s_Step = track != nullptr ? Step::Placing : Step::Off;
            s_Since = coop::clock::NowMs();
            s_Fails = 0;
            s_RetryAt = 0;
            s_Stood = s_HasBack = false;
        }
        if (id != nullptr && track == nullptr && std::strncmp(s_Told, id, IdLength - 1) != 0) {
            std::strncpy(s_Told, id, IdLength - 1);
            Logging.Log("[botw-coop] baan : %s ontbreekt in de mod-bestanden (%d banen bekend)", id, s_Count);
            coop::notify::Post(Tr("Baan ontbreekt: werk de mod bij in de launcher", "Track missing: update the mod in the launcher"));
        }
        return id == nullptr || track != nullptr;
    }

    void OnFrame() {
        if (s_Track == nullptr
#ifdef COOP_REMOTE_PAD
            && s_Test == Test::Off
#endif
        )
            return;
        coop::game::PlayerState st;
        if (!coop::game::IsWorldReady() || !coop::game::ReadPlayer(st) || st.m_PlayerActor == 0) {
            Forget();
            if (s_Step == Step::Ready)
                s_Step = Step::Placing;
            return;
        }
        const std::uint64_t now = coop::clock::NowMs();
        if (s_Track != nullptr && s_Step != Step::Broken) {
            s_Waiting = 0;
            for (const Copy& c : s_Copies)
                s_Waiting += c.m_Asked;
            /* Snelheid over een kwart seconde ; een teleport telt niet. */
            if (now - s_WasMs > 250) {
                const float speed = Far(s_Was, st.m_Pos) * 1000.0f / static_cast<float>(now - s_WasMs);
                s_Speed = now - s_WasMs < 2000 && speed < 60.0f ? speed : 0.0f;
                std::memcpy(s_Was, st.m_Pos, sizeof(s_Was));
                s_WasMs = now;
            }
            /* Zolang alleen het begin nodig is telt de start : Link kan nog een eind verderop staan. */
            const float (&from)[3] = s_OnlyStart ? s_Track->m_Start : st.m_Pos;
            bool want[MaxPieces] = {};
            Choose(*s_Track, from, s_HasBack ? s_Back : from, s_OnlyStart, [](int i) { return s_Copies[i].m_Actor != 0 || s_Copies[i].m_Asked; }, want);
            int order[MaxPieces];
            Order(*s_Track, from, order);
            /* Eerst opruimen, dan pas vragen. */
            for (int i = 0; i < s_Track->m_Pieces; i++)
                if (!want[i] && (s_Copies[i].m_Actor != 0 || s_Copies[i].m_Asked))
                    Remove(i);
            for (int k = 0; k < s_Track->m_Pieces && s_Fails < MaxFails; k++)
                if (want[order[k]])
                    Keep(order[k], now);
            const auto there = [](int i) { return s_Copies[i].m_Actor != 0; };
            s_Long = Complete(*s_Track, from, there, RaceOf(*s_Track));
            if (s_Fails >= MaxFails) {
                for (int i = 0; i < MaxPieces; i++)
                    Remove(i);
                s_Step = Step::Broken;
                Logging.Log("[botw-coop] baan : %s lukt niet, opgegeven", s_Track->m_Id);
                coop::notify::Post(Tr("Baan ontbreekt: werk de mod bij in de launcher", "Track missing: update the mod in the launcher"));
            } else if (s_Step == Step::Placing && Complete(*s_Track, from, there)) {
                s_Step = Step::Ready;
                s_Stood = true;
                s_Fails = 0;
                Logging.Log("[botw-coop] baan : %s staat klaar na %lu ms", s_Track->m_Id, now - s_Since);
                s_Since = now;
            }
        }
#ifdef COOP_REMOTE_PAD
        RunTest(st.m_Pos, now);
#endif
    }

    void Take(const std::uint8_t* data, long size) {
        s_Count = Read(data, size, s_All);
        Logging.Log("[botw-coop] config: %d eigen banen voor de minigames", s_Count);
    }

#ifdef COOP_REMOTE_PAD
    bool DebugCommand(int code) {
        const std::uint64_t now = coop::clock::NowMs();
        coop::game::PlayerState st;
        if (code < 0 || code > 9 || !coop::game::ReadPlayer(st))
            return false;
        if (code <= 5) {
            if (code >= s_Count) {
                Logging.Log("[botw-coop] baan (proef) : baan %d is er niet, %d banen in de mod-bestanden", code, s_Count);
                coop::notify::Post(Tr("Baan ontbreekt: werk de mod bij in de launcher", "Track missing: update the mod in the launcher"));
                return true;
            }
            const Track& t = s_All[code];
            if (s_Test == Test::Play && s_TestOf == code && s_Step == Step::Ready && PutAtStart(t, "baan start"))
                return true;                             /* hij is er al : gewoon opnieuw */
            const bool ok = Far(st.m_Pos, t.m_Ground) < 230.0f ? coop::warp::PlaceAt(t.m_Ground[0], t.m_Ground[1] + 0.8f, t.m_Ground[2], "baan grond")
                                                               : coop::warp::TravelTo(t.m_Ground, t.m_Yaw, "baan");
            Logging.Log("[botw-coop] baan (proef) : naar %s -> %s", t.m_Id, ok ? "onderweg" : "GEWEIGERD");
            if (ok) {
                s_TestOf = code;
                TestStep(Test::Travel, now);
            }
            return true;
        }
        if (s_Test != Test::Play) {
            Logging.Log("[botw-coop] baan (proef) : er loopt geen proef (stand %d, baan %d)", static_cast<int>(s_Test), static_cast<int>(s_Step));
            return true;
        }
        const Track& t = s_All[s_TestOf];
        if (code == 6)
            PutAt(t, t.m_Points / 2, 0.0f, 1.0f, "baan midden");
        else if (code == 7)
            PutAt(t, t.m_Points / 2, t.m_Half - 1.5f, 8.0f, "baan rand");
        else if (code == 8) {
            const int i = Nearest(t, st.m_Pos);
            int there = 0;
            for (const Copy& c : s_Copies)
                there += c.m_Actor != 0;
            Logging.Log("[botw-coop] baan (proef) : %s, %d van %d stukken, Link bij punt %d van %d, %.2f m boven de bodem", t.m_Id, there, t.m_Pieces, i + 1,
                t.m_Points, static_cast<double>(st.m_Pos[1] - t.m_Point[i][1]));
        } else if (code == 9) {
            if (!coop::warp::PlaceAt(t.m_Ground[0], t.m_Ground[1] + 0.8f, t.m_Ground[2], "baan klaar") && !coop::warp::TravelTo(t.m_Ground, t.m_Yaw, "baan klaar"))
                return true;                             /* niet onder hem vandaan halen */
            coop::warmth::g_Comfort.store(false, std::memory_order_relaxed);
            TestStep(Test::Off, now);
            Want(nullptr);
        }
        return true;
    }
#endif

}
