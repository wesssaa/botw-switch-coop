#include "dialogue.hpp"

#include "clock.hpp"
#include "config.hpp"
#include "dialogue_rules.hpp"
#include "game.hpp"
#include "notify.hpp"
#include "player_rows.hpp"
#include "session.hpp"
#include "status.hpp"

#include "lib.hpp"
#include <lib/log/logger_mgr.hpp>

#include <cmath>
#include <cstdio>
#include <cstring>
#include "net_probe.hpp"

using coop::config::Tr;

/* Meldingen worden bewust afgekapt (balk van max. 46 tekens). */
#pragma GCC diagnostic ignored "-Wformat-truncation"

namespace coop::dialogue {

    namespace {
        /* Un même événement redemandé dans ce délai n'est pas réannoncé (le jeu redemande parfois la même
           entrée en boucle ; seules les acceptées passent ici). Fenêtre fixe depuis la dernière annonce :
           une redemande refusée ne la prolonge pas. */
        constexpr std::uint64_t RepeatMs = 5000;
        /* Réception : l'émetteur filtre déjà et TCP ne duplique rien. On ne fusionne que des copies
           identiques reçues très près l'une de l'autre (talk02 : 4 annonces, 2 bandeaux, car les messages
           arrivés pendant les conseils étaient dépilés ensemble puis rejetés par la fenêtre de 5 s). */
        constexpr std::uint64_t ShownRepeatMs = 1000;

        struct Last {
            int m_From = -1;
            char m_Flow[48] = {};
            char m_Entry[48] = {};
            std::uint64_t m_Ms = 0;
        };
        Last s_Sent, s_Shown;
        std::uint32_t s_Logs = 0;
        constexpr int SpectatorRangeM = 50;
        unsigned s_Conversation = 0;
        char s_Flow[48] = {};
        char s_Npc[48] = {};
        Line s_Local;
        Spectator s_Spectator;
        coop::session::SpatialScope s_SpectatorScope;
        std::uint64_t s_LastHud = 0;
        std::uint64_t s_NextLookup = 0;
        bool s_SpectatorVisible = false;
        int PartnerDistance(int from);

        void PublishLocal(std::uint64_t now) {
            s_Local.m_SeenAt = now;
            g_LocalLine.Store(s_Local);
        }

        void CloseLocal(std::uint64_t now) {
            s_Flow[0] = '\0';
            if (s_Local.m_Label[0] == '\0')
                return;
            ++s_Local.m_Page;
            s_Local.m_Bank[0] = s_Local.m_Label[0] = '\0';
            PublishLocal(now);
        }

        void UpdateSpectator(std::uint64_t now, const coop::game::LoadedStage& stage, bool busy) {
            if (coop::config::g_DesktopHudPort.load(std::memory_order_relaxed) == 0)
                return;
            const auto mode = coop::config::g_Dialogue;
            Line remote;
            const bool fresh = g_RemoteLine.TryLoad(remote) && remote.m_Label[0] != '\0' &&
                now - remote.m_SeenAt < LineLifetimeMs;
            const bool sameVisit = fresh && remote.m_Scope.Matches(coop::players::WorldScope(stage)) && (coop::players::Many() ||
                (remote.m_From == coop::session::g_Remote.Id() && coop::session::g_Remote.IsActive()));
            coop::status::HudSample hud;
            const bool gameplay = sameVisit && coop::game::IsWorldReady() && coop::status::g_Hud.TryLoad(hud) && hud.m_Visible;
            const bool visible = gameplay && !busy && mode != static_cast<unsigned>(Mode::Individual);
            const int distance = visible ? PartnerDistance(remote.m_From) : -1;
#ifdef COOP_TEST_RUTA
            static unsigned s_LastTraceConversation = 0, s_LastTracePage = 0;
            if (fresh && (s_LastTraceConversation != remote.m_Conversation || s_LastTracePage != remote.m_Page)) {
                s_LastTraceConversation = remote.m_Conversation;
                s_LastTracePage = remote.m_Page;
                Logging.Log("[botw-coop] dialoog : toeschouwer %u/%u, bezoek=%d gebeurtenis=%d spel=%d modus=%u afstand=%d",
                    remote.m_Conversation, remote.m_Page, sameVisit, busy, gameplay, mode, distance);
            }
#endif
            if (distance < 0 || distance > SpectatorRangeM) {
                if (s_SpectatorVisible)
                    g_Spectator.Store({now});
                s_SpectatorVisible = false;
                return;
            }
            const bool changed = !s_SpectatorScope.Matches(remote.m_Scope) || s_Spectator.m_From != remote.m_From ||
                s_Spectator.m_Conversation != remote.m_Conversation || s_Spectator.m_Page != remote.m_Page;
            if (changed) {
                s_SpectatorScope = remote.m_Scope;
                s_Spectator = {now, remote.m_Conversation, remote.m_Page, mode, remote.m_From, {}};
                s_NextLookup = now;
            }
            if (s_Spectator.m_Text[0] == '\0' && now >= s_NextLookup) {
                s_NextLookup = now + 500;
                char file[64];
                std::snprintf(file, sizeof(file), "EventFlowMsg/%s", remote.m_Bank);
                if (!coop::notify::LookupMessage(file, remote.m_Label, s_Spectator.m_Text, sizeof(s_Spectator.m_Text), true)) {
                    if (s_SpectatorVisible)
                        g_Spectator.Store({now});
                    s_SpectatorVisible = false;
#ifdef COOP_TEST_RUTA
                    Logging.Log("[botw-coop] dialoog : tekst %s:%s lokaal niet beschikbaar, J%d pagina %u",
                        file, remote.m_Label, remote.m_From, remote.m_Page);
#endif
                } else {
                    Logging.Log("[botw-coop] dialoog : tekst %s:%s lokaal opgelost (%zu bytes), J%d gesprek %u pagina %u",
                        file, remote.m_Label, std::strlen(s_Spectator.m_Text), remote.m_From, remote.m_Conversation, remote.m_Page);
                }
            }
            if (s_Spectator.m_Text[0] == '\0')
                return;
            if (changed || !s_SpectatorVisible || now - s_LastHud >= 300 || s_Spectator.m_Reveal != remote.m_Reveal) {
                s_Spectator.m_Reveal = remote.m_Reveal;
                s_Spectator.m_PeerTrack = remote.m_Scope.m_PeerTrack;
                s_Spectator.m_At = s_LastHud = now;
                g_Spectator.Store(s_Spectator);
            }
            s_SpectatorVisible = true;
        }

        bool Repeated(Last& last, int from, const char* flow, const char* entry, std::uint64_t windowMs,
            std::uint64_t now) {
            const bool same = last.m_From == from && std::strcmp(last.m_Flow, flow) == 0 &&
                std::strcmp(last.m_Entry, entry) == 0 && now - last.m_Ms < windowMs;
            if (same)
                return true; /* la fenêtre part de la dernière annonce, pas de la dernière redemande */
            last.m_From = from;
            std::snprintf(last.m_Flow, sizeof(last.m_Flow), "%s", flow);
            std::snprintf(last.m_Entry, sizeof(last.m_Entry), "%s", entry);
            last.m_Ms = now;
            return false;
        }

        /* Distance au partenaire d'après ses positions reçues, -1 s'il n'est pas en jeu. */
        int PartnerDistance(int from) {
            coop::session::Sample prev, last;
            std::uint64_t updates = 0;
            coop::game::PlayerState st;
            if (coop::players::Many()) { /* de spreker zelf, ook als hij niet onze maat is */
                float at[3];
                if (!coop::game::ReadPlayer(st) || !coop::players::PosIn(from, coop::game::ReadLoadedStage().m_Key, coop::clock::NowMs(), at))
                    return -1;
                const float dx = at[0] - st.m_Pos[0], dy = at[1] - st.m_Pos[1], dz = at[2] - st.m_Pos[2];
                return static_cast<int>(std::sqrt(dx * dx + dy * dy + dz * dz));
            }
            if (!coop::session::g_Remote.Snapshot(prev, last, updates) || !coop::game::ReadPlayer(st))
                return -1;
            if (coop::clock::NowMs() - last.m_TimeMs > 3000)
                return -1;
            const float dx = last.m_Mtx[3] - st.m_Pos[0], dy = last.m_Mtx[7] - st.m_Pos[1], dz = last.m_Mtx[11] - st.m_Pos[2];
            return static_cast<int>(std::sqrt(dx * dx + dy * dy + dz * dz));
        }
    }

    void OnLocalEvent(const char* flow, const char* entry, bool accepted, bool replay) {
        if (!accepted || replay || coop::config::g_Dialogue == static_cast<unsigned>(Mode::Individual))
            return;
        if (!IsConversation(flow, entry))
            return;
        const auto now = coop::clock::NowMs();
        const auto stage = coop::game::ReadLoadedStage();
        CloseLocal(now);
        s_Local = {};
        s_Local.m_Stage = stage.m_Revision;
        if (s_Conversation == 0)
            s_Conversation = static_cast<unsigned>(now);
        s_Local.m_Conversation = ++s_Conversation;
        NpcLabel(flow, entry, s_Npc);
        std::snprintf(s_Flow, sizeof(s_Flow), "%s", flow);
        if (Repeated(s_Sent, 0, flow, entry, RepeatMs, now))
            return;
        coop::cutscene::Demo talk;
        std::snprintf(talk.m_Event, sizeof(talk.m_Event), "%s", flow);
        std::snprintf(talk.m_Entry, sizeof(talk.m_Entry), "%s", entry);
        talk.m_Ms = now;
        const bool pushed = g_Outgoing.Push(talk);
        if (s_Logs++ < 80)
            Logging.Log("[botw-coop] dialoog : %s / %s %s", flow, entry,
                pushed ? "gemeld aan de partner" : "niet gemeld (wachtrij vol)");
    }

    bool OnLocalLine(const char* file, const char* label, int initialReveal) {
        constexpr char Prefix[] = "EventFlowMsg/";
        if (s_Flow[0] == '\0' || s_Local.m_Stage == 0 || !coop::cutscene::IsEventActive() ||
            std::strncmp(file, Prefix, sizeof(Prefix) - 1) != 0)
            return false;
        const char* bank = file + sizeof(Prefix) - 1;
        if (!MatchesDialogueBank(s_Flow, s_Npc, bank) || !MessageToken(bank) || !MessageToken(label) ||
            std::strlen(label) >= sizeof(s_Local.m_Label) || std::strncmp(label, "Near", 4) == 0)
            return false;
        /* Une nouvelle résolution de la même réplique peut fournir un nouveau panneau natif.
           La conserver sans changer la page ni remettre le curseur à zéro. */
        if (std::strcmp(bank, s_Local.m_Bank) == 0 && std::strcmp(label, s_Local.m_Label) == 0)
            return true;
        std::snprintf(s_Local.m_Bank, sizeof(s_Local.m_Bank), "%s", bank);
        std::snprintf(s_Local.m_Label, sizeof(s_Local.m_Label), "%s", label);
        ++s_Local.m_Page;
        s_Local.m_Reveal = initialReveal;
        PublishLocal(coop::clock::NowMs());
        return true;
    }

    void OnFrame() {
        const auto now = coop::clock::NowMs();
        const auto stage = coop::game::ReadLoadedStage();
        const bool busy = coop::cutscene::IsEventActive();
        if (s_Flow[0] != '\0' && (!busy || s_Local.m_Stage != stage.m_Revision))
            CloseLocal(now);
        else if (s_Local.m_Label[0] != '\0') {
            if (now - s_Local.m_SeenAt >= 150) {
                const int reveal = s_Local.m_Reveal < RevealScale
                    ? coop::notify::DialogueReveal() : RevealUnknown;
                if (reveal > s_Local.m_Reveal) {
                    s_Local.m_Reveal = reveal;
                    PublishLocal(now);
                } else if (now - s_Local.m_SeenAt >= 800) {
                    PublishLocal(now);
                }
            }
        }
        UpdateSpectator(now, stage, busy);
        coop::cutscene::Demo talk;
        for (int n = 0; n < 4 && g_Incoming.Pop(talk); n++) {
            if (coop::config::g_Dialogue == static_cast<unsigned>(Mode::Individual))
                continue;
            /* Heure d'arrivee, pas de depilement : des messages restes en file pendant un conseil
               sortent ensemble mais sont arrives a des secondes d'intervalle. */
            const auto arrived = talk.m_Ms != 0 ? talk.m_Ms : coop::clock::NowMs();
            if (Repeated(s_Shown, talk.m_From, talk.m_Event, talk.m_Entry, ShownRepeatMs, arrived)) {
                if (s_Logs++ < 80)
                    Logging.Log("[botw-coop] dialoog van de partner : J%d %s / %s, kopie samengevoegd", talk.m_From,
                        talk.m_Event, talk.m_Entry);
                continue;
            }
            char npc[32], label[48], name[64];
            NpcLabel(talk.m_Event, talk.m_Entry, npc);
            /* Naam zoals het spel hem geeft (ActorType/NPC, « <acteur>_Name »). Geen naam, of het spel in een andere taal dan de mod : "iemand",
               nooit de technische naam van de acteur. */
            std::snprintf(label, sizeof(label), "%s_Name", npc);
            if (coop::notify::OtherLanguage() || !coop::notify::LookupMessage("ActorType/NPC", label, name, sizeof(name)))
                std::snprintf(name, sizeof(name), "%s", Tr("iemand", "someone"));
            const int dist = PartnerDistance(talk.m_From);
            char text[112];
            if (dist >= 0)
                std::snprintf(text, sizeof(text), Tr("%s praat met %s (%d m)", "%s is talking to %s (%d m)"), coop::net_probe::Name(talk.m_From).c, name, dist);
            else
                std::snprintf(text, sizeof(text), Tr("%s praat met %s", "%s is talking to %s"), coop::net_probe::Name(talk.m_From).c, name);
            coop::notify::Post(text, coop::notify::TagExtra);
            if (s_Logs++ < 80)
                Logging.Log("[botw-coop] dialoog van de partner : J%d %s / %s, banner \"%s\"", talk.m_From,
                    talk.m_Event, talk.m_Entry, text);
        }
    }
}
