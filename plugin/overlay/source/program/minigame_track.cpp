#include "minigame_track.hpp"

#include "clock.hpp"
#include "config.hpp"
#include "game.hpp"
#include "minigame_track_rules.hpp"
#include "notify.hpp"
#include "seqvalue.hpp"

#include "lib.hpp"
#include <lib/log/logger_mgr.hpp>

#include <cstring>

/* Zie minigame_track.hpp. */
namespace coop::minigame_track {

    namespace {
        using namespace coop::minigame_track_rules;

        constexpr int Slots = 12;                      /* zes rijen : 14 m achter Link tot ongeveer 120 m voor hem */

        struct PostActor {
            coop::game::ActorHandle m_Handle;
            std::uintptr_t m_Actor = 0;
            std::uint32_t m_Id = 0;
            int m_Post = -1;
        };
        PostActor s_Posts[Slots];
        int s_Stood = 0, s_Failed = 0;                 /* van deze baan, voor het logboek */

        /* Het spel zelf laat een speld op de kaart, op de minimap en in de wereld zien. De eigen spelden van de speler blijven staan : wij
           nemen een vrije, en zijn ze allemaal bezet dan komt er geen. */
        int s_Pin = -1, s_PinGate = -1;
        float s_PinAt[3] = {};

        struct Text { std::uint64_t m_At = 0; char m_Line[64] = {}; };
        SeqValue<Text> s_Guide;

        void RemovePost(PostActor& p) {
            if (p.m_Actor != 0) {
                if (coop::game::IsSameActor(p.m_Actor, p.m_Id))
                    coop::game::DeleteActor(p.m_Actor);
            } else if (p.m_Handle.m_Unit != 0)
                coop::game::CancelActorRequest(p.m_Handle);
            p = {};
        }

        void DropPin() {
            /* Is er intussen een save geladen, dan kan in dat vak een speld van de speler zelf staan : alleen de onze gaat weg. */
            coop::game::MapStamp pin;
            if (s_Pin >= 0 && coop::game::ReadMapPin(s_Pin, pin) && Far(pin.m_Pos, s_PinAt) < 1.0f)
                coop::game::RemoveMapPin(s_Pin);
            s_Pin = s_PinGate = -1;
        }

        void KeepPin(const Course& c, int next) {
            if (next == s_PinGate || next >= c.m_Count)
                return;
            s_PinGate = next;
            for (int i = coop::game::MapPinCount() - 1; s_Pin < 0 && i >= 0; i--) {
                coop::game::MapStamp pin;
                if (coop::game::ReadMapPin(i, pin) && (pin.m_Flags & 0x10) == 0)
                    s_Pin = i;
            }
            std::memcpy(s_PinAt, c.m_Gates[next].m_Pos, sizeof(s_PinAt));
            const bool ok = s_Pin >= 0 && coop::game::PlaceMapPin(s_Pin, s_PinAt);
            if (!ok || next == 0)
                Logging.Log("[botw-coop] minigame baan : speld bij poort %d %s", next + 1, ok ? "gezet" : "niet gezet (geen vrije speld)");
        }

        /* Een verzoek per beeld. */
        void KeepPosts(const Course& c, int next, const float (&player)[3], bool quiet) {
            int first = 0, end = 0;
            Window(c, Along(c, next, player), Slots, first, end);
            for (int i = first; i < end; i++) {
                PostActor& p = s_Posts[i % Slots];
                float pos[3], yaw = 0.0f;
                if (p.m_Post != i) {
                    if (quiet)
                        return;
                    RemovePost(p);
                    p.m_Post = i;
                    if (!PostAt(c, i, pos, yaw))
                        continue;
                    if (!coop::game::RequestCreateActor(c.m_Edge.m_Actor, pos, p.m_Handle) && s_Failed++ < 3)
                        Logging.Log("[botw-coop] minigame baan : paal %d (%s) geweigerd door het spel", i, c.m_Edge.m_Actor);
                    return;
                }
                if (p.m_Actor != 0 || p.m_Handle.m_Unit == 0 || coop::game::GetReadyActor(p.m_Handle) == 0)
                    continue;
                PostAt(c, i, pos, yaw);
                float mtx[12];
                MatrixAt(pos, yaw, mtx);
                p.m_Actor = coop::game::ReleaseAndWakeIceBlock(p.m_Handle, mtx);
                p.m_Id = p.m_Actor != 0 ? coop::game::GetActorId(p.m_Actor) : 0;
                p.m_Handle = {};
                if (p.m_Actor == 0 && s_Failed++ < 3)
                    Logging.Log("[botw-coop] minigame baan : paal %d MISLUKT", i);
                if (p.m_Actor != 0 && (++s_Stood == 1 || s_Stood == Slots))
                    Logging.Log("[botw-coop] minigame baan : %d palen gezet van %d, de laatste op (%.1f %.1f %.1f)", s_Stood, Posts(c),
                        static_cast<double>(pos[0]), static_cast<double>(pos[1]), static_cast<double>(pos[2]));
            }
        }

        void KeepGuide(const Course& c, int next, const float (&player)[3]) {
            static std::uint64_t s_Next = 0;
            const std::uint64_t now = coop::clock::NowMs();
            if (now < s_Next)
                return;
            s_Next = now + 150;
            Text t;
            t.m_At = now;
            /* Een melding staat op dezelfde plek : dan even geen poort. */
            if (next < c.m_Count && !coop::notify::IsShowingAny()) {
                const float* g = c.m_Gates[next].m_Pos;
                float fx = 0.0f, fz = 0.0f;
                /* Klimmen gaat omhoog : daar zegt links of rechts van de camera niets. */
                const bool turn = c.m_Way != Way::Climb && coop::game::ReadCameraHeading(fx, fz);
                GuideText(c, next, Far(player, g), turn ? SideOf(fx, fz, g[0] - player[0], g[2] - player[2]) : Side::Ahead, coop::config::g_English,
                    t.m_Line, sizeof(t.m_Line));
            }
            s_Guide.Store(t);
        }
    }

    void OnFrame(const Course& c, int next, const float (&player)[3], bool racing, bool quiet) {
        if (c.m_Count == 0)
            return;
        KeepPin(c, next);
        KeepPosts(c, next, player, quiet);
        if (racing)
            KeepGuide(c, next, player);
    }

    void Remove() {
        for (PostActor& p : s_Posts)
            RemovePost(p);
        DropPin();
        s_Guide.Store(Text {});
        s_Stood = s_Failed = 0;
    }

    void Forget() {
        for (PostActor& p : s_Posts) {
            if (p.m_Actor == 0 && p.m_Handle.m_Unit != 0)
                coop::game::CancelActorRequest(p.m_Handle);
            p = {};
        }
        s_PinGate = -1;                                /* na het laden zelf weer zetten ; het vak blijft van ons */
        s_Guide.Store(Text {});
    }

    bool Guide(char* out, std::size_t cap) {
        Text t;
        if (!s_Guide.TryLoad(t) || t.m_Line[0] == '\0' || coop::clock::NowMs() - t.m_At > 1000)
            return false;
        std::snprintf(out, cap, "%s", t.m_Line);
        return true;
    }

}
