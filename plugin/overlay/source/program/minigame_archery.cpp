#include "minigame_archery.hpp"

#include "arrow_rules.hpp"
#include "champion_fx.hpp"
#include "clock.hpp"
#include "config.hpp"
#include "game.hpp"
#include "leftovers.hpp"
#include "minigame_archery_rules.hpp"
#include "minigame_bow.hpp"
#include "net_probe.hpp"
#include "notify.hpp"
#include "rune_share.hpp"
#include "session.hpp"
#include "warp.hpp"

#include "lib.hpp"
#include <lib/log/logger_mgr.hpp>

#include <atomic>
#include <cmath>
#include <cstdio>
#include <cstring>

#pragma GCC diagnostic ignored "-Wformat-truncation"

/* Zie minigame_archery.hpp. Nog niet in het spel gezien. */
namespace coop::minigame_archery {

    namespace {
        using coop::config::Tr;
        namespace fx = coop::champion_fx;

        constexpr std::uint64_t CreateMs = 40000, RetryMs = 5000, VolleyMs = 300; /* salvo van drie : tot 160 ms */
        constexpr int MaxRefusals = 3;
        constexpr float TipM = 0.7f;                   /* de punt van een pijl zit zoveel voor zijn plek */


        std::uint32_t s_Run = 0;
        int s_Round = 1;
        std::uint64_t s_Clock = 0;                     /* 0 : nog niet begonnen */
        Board s_Board;
        bool s_Alone = true;
        std::atomic<bool> s_Watching { false };
        std::uint64_t s_HitShots[8] = {};              /* vertrek van de laatste schoten die raak waren */
        int s_HitShot = 0;
        bool s_WrongTold = false;

        coop::rune_share::Queue<Hit, 32> s_Out, s_In;

        /* ---- Doelen ---- */

        enum class CopyState : std::uint8_t { None, Requested, Alive };
        struct Copy {
            CopyState m_State = CopyState::None;
            std::uintptr_t m_Actor = 0;
            std::uint32_t m_Id = 0;
            int m_Missing = 0;
            std::uint64_t m_SinceMs = 0;
            int m_Pop = -1;                            /* doel dat dit beeld uit elkaar spat */
            fx::Pair m_Pair;
        };
        Copy s_Copies[SlotCount];
        coop::game::ActorHandle s_Handles[SlotCount];  /* vast geheugen : het spel schrijft erin tot de acteur klaar is */
        std::uint64_t s_RetryAt = 0;
        int s_Refusals = 0;

        const char* NameOf(int slot) { return Actors[static_cast<int>(Slots[slot].m_Kind)]; }

        std::uint32_t TimeAt(std::uint64_t now) {
            const std::uint64_t ms = s_Clock != 0 && now >= s_Clock ? now - s_Clock : PlayMs;
            return ms < PlayMs ? static_cast<std::uint32_t>(ms) : PlayMs;
        }

        void RemoveCopy(int slot) {
            Copy& c = s_Copies[slot];
            if (c.m_State == CopyState::Requested)
                coop::game::CancelActorRequest(s_Handles[slot]);
            else if (c.m_State == CopyState::Alive) {
                if (coop::leftovers::Check(c.m_Actor, c.m_Id, c.m_Missing, NameOf(slot)) == coop::leftovers::Seen::Here) {
                    fx::Stop(c.m_Pair);
                    coop::game::DeleteActor(c.m_Actor);
                } else
                    coop::leftovers::Add(c.m_Actor, c.m_Id, NameOf(slot));
            }
            c = {};
        }

        /* Een aanvraag per beeld. */
        bool Request(int slot, const float (&player)[3], std::uint64_t now) {
            if (Broken() || now < s_RetryAt)
                return false;
            s_Handles[slot] = {};
            if (!coop::game::RequestCreateActor(NameOf(slot), player, s_Handles[slot])) {
                s_RetryAt = now + RetryMs;
                s_Refusals++;
                Logging.Log("[botw-coop] boogschieten : het spel weigert \"%s\" (%d van %d, oude mod-bestanden ?)", NameOf(slot), s_Refusals, MaxRefusals);
                return false;
            }
            s_Refusals = 0;
            s_Copies[slot].m_State = CopyState::Requested;
            s_Copies[slot].m_SinceMs = now;
            return true;
        }

        void Await(int slot, std::uint64_t now) {
            Copy& c = s_Copies[slot];
            const int status = coop::game::GetHandleStatus(s_Handles[slot]);
            if (const auto actor = status == 2 ? coop::game::ReleaseAndWakeActor(s_Handles[slot]) : 0; actor != 0) {
                coop::leftovers::Forget(actor);
                c.m_Actor = actor;
                c.m_State = CopyState::Alive;
                Logging.Log("[botw-coop] boogschieten : doel %d (%s) staat klaar na %lu ms", slot + 1, NameOf(slot), now - c.m_SinceMs);
                c.m_SinceMs = now;
            } else if (const bool failed = s_Handles[slot].m_Failed || status == 3 || status == 5; failed || now - c.m_SinceMs > CreateMs) {
                Logging.Log("[botw-coop] boogschieten : doel %d (%s) maken MISLUKT (status %d)", slot + 1, NameOf(slot), status);
                s_RetryAt = now + RetryMs;
                RemoveCopy(slot);
            }
        }

        /* Matrix van een doel : kijkt naar de schutters. size 0 : piepklein, zo is een model van ons het makkelijkst weg. */
        void Matrix(int target, std::uint32_t ms, float size, float (&out)[12]) {
            float at[3];
            PosAt(target, ms, at);
            const float scale = size > 0.001f ? size : 0.001f;
            const float yaw = YawOf(at);
            at[1] += Lift[static_cast<int>(Slots[target % SlotCount].m_Kind)] * scale;
            minigame_rules::MatrixAt(at, yaw, out);
            for (int i = 0; i < 12; i++)
                if (i % 4 != 3)
                    out[i] *= scale;
        }

        void Show(int slot, std::uint64_t now) {
            Copy& c = s_Copies[slot];
            const auto seen = coop::leftovers::Check(c.m_Actor, c.m_Id, c.m_Missing, NameOf(slot));
            if (seen == coop::leftovers::Seen::Gone && (c.m_Id != 0 || now - c.m_SinceMs > CreateMs))
                RemoveCopy(slot);
            if (seen != coop::leftovers::Seen::Here)
                return;
            const std::uint32_t ms = TimeAt(now);
            const int wave = WaveAt(ms), target = (wave < 0 ? 0 : wave) * SlotCount + slot;
            float mtx[12];
            if (c.m_Pop >= 0) {
                /* Zijn eigen "stuk" van het spel, vastgezet op zijn plek ; het model is vanaf nu weg. */
                Matrix(c.m_Pop, ms, 1.0f, mtx);
                fx::Stop(c.m_Pair);
                fx::Emit(c.m_Actor, "Disappear", fx::Both, c.m_Pair);
                fx::Place(c.m_Pair, mtx);
                c.m_Pop = -1;
            }
            Matrix(target, ms, wave >= 0 && s_Board.Of(target) == Owner::Free ? SizeAt(target, ms) : 0.0f, mtx);
            coop::game::SetActorMtx(c.m_Actor, mtx);
        }

        /* Weg ermee, voor wie hem ook raakte. */
        void Pop(int target, std::uint32_t ms) {
            if (SizeAt(target, ms) > 0.0f)
                s_Copies[target % SlotCount].m_Pop = target;
        }

        /* ---- Treffers ---- */

        void Ask(int target) {
            Hit h;
            h.m_Run = s_Run;
            h.m_Round = s_Round;
            h.m_Target = target;
            s_Out.Push(h);
        }

        bool Take(int target, std::uint32_t ms, std::uint64_t now) {
            if (!s_Board.Take(target, s_Alone, now))
                return false;
            Pop(target, ms);
            if (!s_Alone)
                Ask(target);
            Logging.Log("[botw-coop] boogschieten : doel %d geraakt na %u ms, %d waard, %s, nu %d punten", target, static_cast<unsigned>(ms), PointsOf(target),
                s_Alone ? "van ons" : "vraag aan de server", s_Board.Points());
            return true;
        }

        void HearHits(std::uint32_t ms) {
            Hit h;
            while (s_In.Pop(h)) {
                if (h.m_Run != s_Run || h.m_Round != s_Round)
                    continue;
                const bool mine = h.m_From == coop::session::g_LocalId.load(), asked = s_Board.Of(h.m_Target) != Owner::Free;
                if (!s_Board.Decide(h.m_Target, mine))
                    continue;
                if (!asked)
                    Pop(h.m_Target, ms);
                Logging.Log("[botw-coop] boogschieten : doel %d is van %s (J%d), nu %d punten", h.m_Target, mine ? "ons" : "een ander", h.m_From, s_Board.Points());
                if (asked && !mine) {
                    char msg[96];
                    std::snprintf(msg, sizeof(msg), Tr("%s was net iets sneller", "%s was a bit faster"), coop::net_probe::Name(h.m_From).c);
                    coop::notify::Post(msg, coop::notify::TagMinigame);
                }
            }
        }
    }

    void Begin(std::uint32_t run, int round) {
        s_Run = run;
        s_Round = round;
        s_Clock = 0;
        s_Board.Clear();
        s_WrongTold = false;
        for (std::uint64_t& at : s_HitShots)
            at = 0;
        for (Copy& c : s_Copies)
            c.m_Pop = -1;
        s_Watching.store(false, std::memory_order_release);
    }

    void Start(std::uint64_t now) {
        s_Clock = now;
        int ready = 0;
        for (const Copy& c : s_Copies)
            ready += c.m_State == CopyState::Alive;
        Logging.Log("[botw-coop] boogschieten : begonnen, %d van %d doelen staan klaar", ready, SlotCount);
    }

    int Points() { return s_Board.Points(); }
    bool Broken() { return s_Refusals >= MaxRefusals; }
    bool Watching() { return s_Watching.load(std::memory_order_acquire); }

    void OnFrame(const float (&player)[3], bool alone, std::uint64_t now) {
        s_Alone = alone;
        const std::uint32_t ms = TimeAt(now);
        s_Watching.store(ms < PlayMs, std::memory_order_release);
        HearHits(ms);
        if (const int again = s_Board.Ask(now); again >= 0)
            Ask(again);
        bool asked = false;
        for (int i = 0; i < SlotCount; i++) {
            if (s_Copies[i].m_State == CopyState::None)
                asked = asked || Request(i, player, now);
            else if (s_Copies[i].m_State == CopyState::Requested)
                Await(i, now);
            else
                Show(i, now);
        }
    }

    void Remove() {
        for (int i = 0; i < SlotCount; i++)
            RemoveCopy(i);
        s_Clock = 0;
        s_Refusals = 0;
        s_Watching.store(false, std::memory_order_release);
    }

    void Forget() {
        /* Als bij de schokgolf : zelf wissen wat er nog staat, anders kan het laden blijven hangen (shock.cpp). */
        for (int i = 0; i < SlotCount; i++)
            RemoveCopy(i);
        s_Watching.store(false, std::memory_order_release);
    }

    bool OnArrow(std::uint32_t kind, std::uint64_t shotMs, const float (&from)[3], const float (&to)[3], std::uint64_t now) {
        const std::uint32_t ms = TimeAt(now);
        if (!Watching() || ms >= PlayMs)
            return false;
        if (shotMs == now)
            minigame_bow::Leave(now);                  /* zijn eerste stukje */
        if (!minigame_bow::Counts(shotMs))
            return false;                              /* uit een andere boog, of met meer pijlen tegelijk */
        for (const std::uint64_t at : s_HitShots)
            if (at != 0 && (at > shotMs ? at - shotMs : shotMs - at) < VolleyMs)
                return false;                          /* een schot, een doel */
        const float d[3] = { to[0] - from[0], to[1] - from[1], to[2] - from[2] };
        const float n = std::sqrt(d[0] * d[0] + d[1] * d[1] + d[2] * d[2]);
        if (n < 0.01f)
            return false;
        const float tip[3] = { to[0] + d[0] / n * TipM, to[1] + d[1] / n * TipM, to[2] + d[2] / n * TipM };
        const int first = WaveAt(ms) * SlotCount;
        int hit = -1;
        float part = 2.0f;
        for (int i = first; i < first + SlotCount; i++)
            if (const float t = s_Board.Of(i) == Owner::Free ? HitPart(i, ms, from, tip) : -1.0f; t >= 0.0f && t < part) {
                hit = i;
                part = t;
            }
        if (hit < 0)
            return false;
        if (kind != coop::arrow_rules::Normal) {
            if (!s_WrongTold)
                coop::notify::Post(Tr("Alleen gewone pijlen tellen", "Only normal arrows count"), coop::notify::TagMinigame);
            s_WrongTold = true;
            return false;
        }
        if (!Take(hit, ms, now))
            return false;
        s_HitShots[s_HitShot] = shotMs;
        s_HitShot = (s_HitShot + 1) % 8;
        return true;
    }

    bool OnLine(const char* line) {
        if (std::strncmp(line, "MGHIT ", 6) != 0)
            return false;
        Hit h;
        if (ReadHit(line, GameId, h))
            s_In.Push(h);
        return true;
    }

    int TakeLines(char* out, int cap) {
        Hit h;
        return s_Out.Pop(h) ? WriteHit(GameId, h, out, cap) : 0;
    }

#ifdef COOP_REMOTE_PAD
    void DebugCommand(int code) {
        const std::uint64_t now = coop::clock::NowMs();
        const std::uint32_t ms = TimeAt(now);
        if (ms >= PlayMs || code < 0)
            return;
        const int target = WaveAt(ms) * SlotCount + code % 10;
        if (code < SlotCount) {
            if (SizeAt(target, ms) <= 0.0f || !Take(target, ms, now))
                Logging.Log("[botw-coop] boogschieten (test) : doel %d staat er niet", target);
        } else if (code >= 10 && code < 10 + SlotCount) {
            float at[3];
            PosAt(target, ms, at);
            coop::warp::Turn(std::atan2(at[0] - Stand[0], at[2] - Stand[2]));
            Logging.Log("[botw-coop] boogschieten (test) : Link kijkt naar doel %d, %.0f m ver en %.1f m hoger", target,
                static_cast<double>(std::hypot(at[0] - Stand[0], at[2] - Stand[2])), static_cast<double>(at[1] - Stand[1] - 1.4f));
        }
    }
#endif

}
