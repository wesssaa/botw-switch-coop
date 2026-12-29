#pragma once

#include <atomic>
#include <cstdint>
#include <cstring>

#include "clock.hpp"
#include "game.hpp"
#include "interp.hpp"
#include "seqvalue.hpp"
#include "spatial_scope.hpp"

/*
 * Etat de la session cooperative, partage entre le fil reseau (qui ecrit les
 * echantillons recus) et le fil du jeu (qui les lit pour placer l'acteur
 * distant). Pour l'instant : un seul joueur distant.
 *
 * Un echantillon = la matrice 3x4 de l'acteur du joueur distant (rotation +
 * translation, 12 floats dans l'ordre de sead::Matrix34f) et l'instant local de
 * reception. On garde les deux derniers pour interpoler.
 */
namespace coop::session {

    struct Sample {
        float         m_Mtx[12] = { 1, 0, 0, 0,  0, 1, 0, 0,  0, 0, 1, 0 };
        std::uint64_t m_TimeMs  = 0;
        std::uint64_t m_Track   = 0; /* change avec le joueur, la scene ou la liaison */
    };

    class RemotePlayer {
    public:
        /* Fil reseau (seul ecrivain). */
        void Push(int id, const float mtx[12], const char (&stage)[64], std::uint64_t nowMs) {
            const bool stamped = m_HaveSent;
            m_HaveSent = false;
            std::uint64_t shownMs = 0;
            float late = 0.0f;
            bool repeat = false;
            if (id != m_Writer.m_Id || std::strcmp(stage, m_Writer.m_Stage) != 0
                || nowMs - m_Writer.m_Last.m_TimeMs >= PoseLifetimeMs) {
                m_Writer = {};
                m_Writer.m_Id = id;
                std::memcpy(m_Writer.m_Stage, stage, sizeof(stage));
                m_Writer.m_Last.m_Track = ++m_Track;
                m_Stamp = {};
                if (stamped)
                    m_Stamp.Map(m_SentMs, nowMs, shownMs, late);
            } else if (stamped) {
                const std::uint64_t before = m_Writer.m_Count > 0 ? m_Writer.m_Ring[m_Writer.m_Head].m_TimeMs : 0;
                const float from[3] = { m_Writer.m_Last.m_Mtx[3], m_Writer.m_Last.m_Mtx[7], m_Writer.m_Last.m_Mtx[11] };
                const float to[3] = { mtx[3], mtx[7], mtx[11] };
                if (m_Stamp.Map(m_SentMs, nowMs, shownMs, late)) {
                    coop::interp::Feed(m_Writer.m_Pace, coop::interp::Distance(from, to), shownMs - before);
                    coop::interp::FeedLate(m_Writer.m_Pace, late);
                } else {
                    repeat = true;
                }
            } else {
                const float from[3] = { m_Writer.m_Last.m_Mtx[3], m_Writer.m_Last.m_Mtx[7], m_Writer.m_Last.m_Mtx[11] };
                const float to[3] = { mtx[3], mtx[7], mtx[11] };
                coop::interp::Feed(m_Writer.m_Pace, coop::interp::Distance(from, to), nowMs - m_Writer.m_Last.m_TimeMs);
            }

            m_Writer.m_Prev = m_Writer.m_Last;
            std::memcpy(m_Writer.m_Last.m_Mtx, mtx, sizeof(m_Writer.m_Last.m_Mtx));
            m_Writer.m_Last.m_TimeMs = nowMs;
            if (!repeat) {
                m_Writer.m_Updates++;
                if (stamped)
                    PushAt(shownMs);
                else
                    PushRing(nowMs);
            }
            m_Shared.Store(m_Writer);
            m_Id.store(id, std::memory_order_release);
            m_Received++;
        }

        /* Regel PT : de volgende pose gold op dit moment (klok van de partner). Fil reseau. */
        void SentAt(std::uint32_t ms) {
            m_SentMs = ms;
            m_HaveSent = true;
        }

        void PushAt(std::uint64_t shownMs) {
            State& w = m_Writer;
            w.m_Head = (w.m_Head + 1) % Ring;
            w.m_Ring[w.m_Head] = w.m_Last;
            w.m_Ring[w.m_Head].m_TimeMs = shownMs;
            if (w.m_Count < Ring)
                w.m_Count++;
        }

        /*
         * Historique pour l'interpolation (depuis nl.7.5, poses jusqu'a ~30 Hz). Le fil reseau lit
         * par paquets : plusieurs poses recues dans la meme milliseconde. On les etale alors
         * regulierement entre le paquet precedent et maintenant, comme a l'envoi.
         */
        void PushRing(std::uint64_t nowMs) {
            State& w = m_Writer;
            if (w.m_Count == 0 || nowMs - m_BurstMs > 3) {
                m_BurstBaseMs = w.m_Count > 0 ? w.m_Ring[w.m_Head].m_TimeMs : nowMs;
                m_BurstMs = nowMs;
                m_BurstLen = 0;
            }
            w.m_Head = (w.m_Head + 1) % Ring;
            w.m_Ring[w.m_Head] = w.m_Last;
            if (w.m_Count < Ring)
                w.m_Count++;
            if (m_BurstLen < Ring)
                m_BurstLen++;
            std::uint64_t base = m_BurstBaseMs;
            if (nowMs - base > 250 || base > nowMs)
                base = nowMs > 33u * m_BurstLen ? nowMs - 33u * m_BurstLen : 0;
            const int len = m_BurstLen < w.m_Count ? m_BurstLen : w.m_Count;
            for (int i = 0; i < len; i++) {
                const int idx = (w.m_Head - (len - 1 - i) + Ring) % Ring;
                w.m_Ring[idx].m_TimeMs = base + (nowMs - base) * static_cast<std::uint64_t>(i + 1) / static_cast<std::uint64_t>(len);
            }
        }

    public:
        static constexpr int Ring = 8;

        /* Poses recentes de la scene locale, de la plus ancienne a la plus recente (fil du jeu). */
        int History(Sample (&out)[Ring], std::uint64_t& updates, coop::interp::Pace* pace = nullptr) const {
            char stage[64];
            if (!coop::game::ReadStageKey(stage) || stage[0] == '\0')
                return 0;
            State state;
            for (int attempt = 0; attempt < 8; attempt++) {
                if (!m_Shared.TryLoad(state))
                    continue;
                if (state.m_Id == 0 || std::strcmp(stage, state.m_Stage) != 0
                    || coop::clock::NowMs() - state.m_Last.m_TimeMs >= PoseLifetimeMs)
                    return 0;
                for (int i = 0; i < state.m_Count; i++)
                    out[i] = state.m_Ring[(state.m_Head - (state.m_Count - 1 - i) + Ring) % Ring];
                updates = state.m_Updates;
                if (pace != nullptr)
                    *pace = state.m_Pace;
                return state.m_Count;
            }
            return 0;
        }

        void SetInactive() {
            m_Writer = {};
            m_Shared.Store(m_Writer);
            m_Id.store(0, std::memory_order_release);
        }

        /* Seulement des positions fraiches dans la scene locale. Les canaux non spatiaux
           utilisent IsActive(), qui indique la presence du partenaire dans la session. */
        bool Snapshot(Sample& prev, Sample& last, std::uint64_t& updates) const {
            char stage[64];
            return coop::game::ReadStageKey(stage) && SnapshotInStage(stage, prev, last, updates);
        }

        SpatialScope ScopeInStage(const coop::game::LoadedStage& stage) const {
            Sample prev, last;
            std::uint64_t updates = 0;
            if (stage.m_Revision == 0 || !SnapshotInStage(stage.m_Key, prev, last, updates))
                return {};
            return { stage.m_Revision, last.m_Track };
        }

    private:
        bool SnapshotInStage(const char (&stage)[64], Sample& prev, Sample& last, std::uint64_t& updates) const {
            if (stage[0] == '\0')
                return false;
            State state;
            for (int attempt = 0; attempt < 8; attempt++) {
                if (!m_Shared.TryLoad(state))
                    continue;
                if (state.m_Id == 0 || std::strcmp(stage, state.m_Stage) != 0
                    || coop::clock::NowMs() - state.m_Last.m_TimeMs >= PoseLifetimeMs)
                    return false;
                prev = state.m_Prev;
                last = state.m_Last;
                updates = state.m_Updates;
                return true;
            }
            return false;
        }

    public:
        /* Laatste verse positie van de partner in zijn eigen scene (die niet de onze hoeft te zijn), met die scene. */
        bool SnapshotAnyStage(char (&stage)[64], Sample& last) const {
            State state;
            for (int attempt = 0; attempt < 8; attempt++) {
                if (!m_Shared.TryLoad(state))
                    continue;
                if (state.m_Id == 0 || state.m_Stage[0] == '\0'
                    || coop::clock::NowMs() - state.m_Last.m_TimeMs >= PoseLifetimeMs)
                    return false;
                std::memcpy(stage, state.m_Stage, sizeof(stage));
                last = state.m_Last;
                return true;
            }
            return false;
        }

        /* Scene du partenaire (ex. "MainFieldDungeon/RemainsWater") si sa position est recente ; tout fil. */
        bool RemoteStage(char (&out)[64]) const {
            State state;
            for (int attempt = 0; attempt < 8; attempt++) {
                if (!m_Shared.TryLoad(state))
                    continue;
                if (state.m_Id == 0 || state.m_Stage[0] == '\0'
                    || coop::clock::NowMs() - state.m_Last.m_TimeMs >= PoseLifetimeMs)
                    return false;
                std::memcpy(out, state.m_Stage, sizeof(out));
                out[sizeof(out) - 1] = '\0';
                return true;
            }
            return false;
        }

        bool IsActive() const { return Id() != 0; }
        int Id() const { return m_Id.load(std::memory_order_acquire); }
        /* Compteur de diagnostic du fil reseau. */
        std::uint64_t Updates() const { return m_Received; }
        /* Dernier echantillon ecrit : fil reseau (l'ecrivain) seulement. */
        const Sample& LastUnsafe() const { return m_Writer.m_Last; }

    private:
        static constexpr std::uint64_t PoseLifetimeMs = 3000;

        struct State {
            Sample        m_Prev;
            Sample        m_Last;
            Sample        m_Ring[Ring];
            int           m_Head = 0;
            int           m_Count = 0;
            coop::interp::Pace m_Pace;
            std::uint64_t m_Updates = 0;
            char          m_Stage[64] = {};
            int           m_Id = 0;
        };
        State             m_Writer;   /* copie de travail du fil reseau */
        SeqValue<State>   m_Shared;   /* copie publiee aux autres fils */
        std::atomic<int>  m_Id { 0 };
        std::uint64_t     m_Track = 0;
        std::uint64_t     m_Received = 0;
        std::uint64_t     m_BurstMs = 0, m_BurstBaseMs = 0; /* paquet en cours (fil reseau) */
        int               m_BurstLen = 0;
        coop::interp::Stamp m_Stamp;                        /* fil reseau */
        std::uint32_t     m_SentMs = 0;
        bool              m_HaveSent = false;
    };

    /*
     * Etat du monde annonce par le joueur distant (message TIME). Ecrit par le fil
     * reseau, lu par le fil du jeu ; simples valeurs, une lecture a cheval sur deux
     * mises a jour est sans consequence (on revérifie a la seconde suivante).
     */
    struct RemoteWorld {
        std::atomic<std::uint64_t> m_Updates { 0 };
        std::atomic<int>           m_FromId { 0 };
        std::atomic<float>         m_Time { 0.0f };
        std::atomic<int>           m_NumberOfDays { 0 };
        std::atomic<int>           m_Weather { -1 };
        std::atomic<float>         m_BloodMoonTimer { -1.0f };  /* -1 = non annonce */
        std::atomic<int>           m_Climate { -1 };            /* climat du joueur de reference de la meteo, -1 = inconnu */
    };

    inline RemoteWorld g_RemoteWorld;

#ifdef COOP_REMOTE_PAD
    /*
     * OUTIL DE TEST (-DCOOP_REMOTE_PAD) : manette pilotee par le reseau. Le pilote
     * (tools/pilot.py) envoie des messages PAD ; le fil reseau les range ici et les
     * hooks manette lisent un instantane coherent de la derniere commande.
     */
    struct RemotePadCommand {
        std::uint64_t buttons = 0;
        int x = 0;
        int y = 0;
        std::uint64_t until = 0;
        std::uint64_t sequence = 0;
        std::uint64_t receivedUs = 0;
    };

    class RemotePad {
    public:
        void Write(std::uint64_t buttons, int x, int y, std::uint64_t until, std::uint64_t receivedUs) {
            m_Sequence.fetch_add(1);  // impaire : mise à jour en cours (un seul écrivain)
            m_Buttons.store(buttons);
            m_StickLX.store(x);
            m_StickLY.store(y);
            m_UntilMs.store(until);
            m_ReceivedUs.store(receivedUs);
            m_Sequence.fetch_add(1);
        }

        void Read(RemotePadCommand& last) const {
            const auto sequence = m_Sequence.load();
            if (sequence == last.sequence || (sequence & 1) != 0)
                return;
            const RemotePadCommand next{m_Buttons.load(), m_StickLX.load(), m_StickLY.load(),
                m_UntilMs.load(), sequence, m_ReceivedUs.load()};
            if (m_Sequence.load() == sequence)
                last = next;
        }

    private:
        std::atomic<std::uint64_t> m_Buttons { 0 };
        std::atomic<int>           m_StickLX { 0 };
        std::atomic<int>           m_StickLY { 0 };
        std::atomic<std::uint64_t> m_UntilMs { 0 };
        std::atomic<std::uint64_t> m_ReceivedUs { 0 };
        std::atomic<std::uint64_t> m_Sequence { 0 };
    };

    inline RemotePad g_RemotePad;
#endif

    /* Identifiant attribue par le relais (0 tant que non connecte). */
    inline std::atomic<int> g_LocalId { 0 }; /* de netwerkdraad schrijft, de speldraad leest */

    inline RemotePlayer g_Remote;

    /* Speldraad -> netwerkdraad : deze speler moet onze maat zijn (we teleporteren naar hem), 0 : maakt niet uit. */
    inline std::atomic<int> g_WantMate { 0 };

    /* Huidige interpolatievertraging, voor de regel "net tempo". */
    inline std::atomic<float> g_InterpDelayMs { 0.0f };

}
