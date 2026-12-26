#include "map_share.hpp"

#include "clock.hpp"
#include "config.hpp"
#include "game.hpp"
#include "map_marker.hpp"
#include "minigame_guard.hpp"
#include "pin_rules.hpp"
#include "players.hpp"
#include "session.hpp"

#include "lib.hpp"
#include <lib/log/logger_mgr.hpp>

#include <cmath>
#include <cstdint>
#include <cstring>

namespace coop::map_share {

    namespace {

        constexpr int EveryFrames = 30;      /* deux fois par seconde a 60 images/s */
        constexpr int MaxStamps = 128;       /* la reserve du jeu en a 100 */
        constexpr int MaxSendPerTick = 24;
        constexpr int MaxApplyPerTick = 64;
        constexpr int Tombstones = 32;
        constexpr std::uint64_t TombstoneMs = 60000;  /* un tampon retire n'est pas repose par un envoi en retard */
        constexpr int SettleTicks = 3;       /* monde pret depuis ~1,5 s avant de lire la reserve */
        constexpr int MassRemoval = 10;      /* plus de retraits d'un coup : reserve rechargee, pas un joueur */
        constexpr int StampIconFirst = 27;   /* MapStamp00 .. MapStamp09 */
        constexpr int StampIconLast = 36;

        struct Entry {
            int   m_Icon = 0;
            float m_Pos[3] = {};
        };

        struct PinState {
            bool  m_Active = false;
            int   m_Owner = 0;       /* spelernummer, alleen bij een ontvangen speld */
            float m_Pos[3] = {};
        };

        Entry s_Known[MaxStamps];  /* tampons que l'autre connait deja (envoyes ou recus) ; garde pendant ses absences */
        int s_KnownN = 0;
        bool s_KnownValid = false;
        bool s_ResendAll = true;   /* a son retour : lui renvoyer tous nos tampons (il pose ceux qui lui manquent) */
        int s_ResendCursor = 0;
        struct Tomb {
            Entry         m_E;
            std::uint64_t m_AtMs = 0;
        };
        Tomb s_Tombs[Tombstones];
        int s_TombNext = 0;
        PinState s_Pins[PinCount];
        bool s_PinsValid = false;
        PinState s_Theirs[PinCount];   /* laatste spelden van de partner, ook als wij ze niet tonen */
        int s_Settle = 0;
        std::uint64_t s_Frames = 0;
        int s_Sent = 0, s_Applied = 0;

        bool Near(const float* a, const float* b) {
            const float dx = a[0] - b[0], dz = a[2] - b[2], dy = a[1] - b[1];
            return dx * dx + dz * dz < 1.0f && std::fabs(dy) < 4.0f;
        }

        bool Shareable(const coop::game::MapStamp& s) {
            return (s.m_Flags & 0x10) != 0 && s.m_Icon >= StampIconFirst && s.m_Icon <= StampIconLast
                && std::isfinite(s.m_Pos[0]) && std::isfinite(s.m_Pos[1]) && std::isfinite(s.m_Pos[2])
                && !coop::map_marker::IsPartnerStamp(s);
        }

        /* Tampons actifs du joueur (sans le tampon « partenaire »), -1 si la reserve est illisible. */
        int ReadStamps(Entry* out, std::uintptr_t* objects) {
            const int n = coop::game::MapStampCount();
            if (n < 0)
                return -1;
            int k = 0;
            for (int i = 0; i < n && k < MaxStamps; i++) {
                coop::game::MapStamp s;
                if (!coop::game::ReadMapStamp(i, s) || !Shareable(s))
                    continue;
                out[k].m_Icon = s.m_Icon;
                std::memcpy(out[k].m_Pos, s.m_Pos, sizeof(out[k].m_Pos));
                if (objects != nullptr)
                    objects[k] = s.m_Object;
                k++;
            }
            return k;
        }

        int FindEntry(const Entry* list, int n, int icon, const float* pos) {
            for (int i = 0; i < n; i++)
                if (list[i].m_Icon == icon && Near(list[i].m_Pos, pos))
                    return i;
            return -1;
        }

        void KnownAdd(int icon, const float* pos) {
            if (FindEntry(s_Known, s_KnownN, icon, pos) >= 0 || s_KnownN >= MaxStamps)
                return;
            s_Known[s_KnownN].m_Icon = icon;
            std::memcpy(s_Known[s_KnownN].m_Pos, pos, sizeof(s_Known[s_KnownN].m_Pos));
            s_KnownN++;
        }

        void KnownRemove(int index) {
            s_Known[index] = s_Known[s_KnownN - 1];
            s_KnownN--;
        }

        void Bury(int icon, const float* pos) {
            Tomb& t = s_Tombs[s_TombNext];
            s_TombNext = (s_TombNext + 1) % Tombstones;
            t.m_E.m_Icon = icon;
            std::memcpy(t.m_E.m_Pos, pos, sizeof(t.m_E.m_Pos));
            t.m_AtMs = coop::clock::NowMs() + 1;
        }

        bool Buried(int icon, const float* pos) {
            const std::uint64_t now = coop::clock::NowMs();
            for (const Tomb& t : s_Tombs)
                if (t.m_AtMs != 0 && now - t.m_AtMs < TombstoneMs && t.m_E.m_Icon == icon && Near(t.m_E.m_Pos, pos))
                    return true;
            return false;
        }

        bool ReadPin(int i, PinState& out) {
            coop::game::MapStamp p;
            if (!coop::game::ReadMapPin(i, p))
                return false;
            out.m_Active = (p.m_Flags & 0x10) != 0;
            std::memcpy(out.m_Pos, p.m_Pos, sizeof(out.m_Pos));
            return true;
        }

        bool PinChanged(const PinState& a, const PinState& b) {
            if (a.m_Active != b.m_Active)
                return true;
            if (!a.m_Active)
                return false;
            const float dx = a.m_Pos[0] - b.m_Pos[0], dy = a.m_Pos[1] - b.m_Pos[1], dz = a.m_Pos[2] - b.m_Pos[2];
            return dx * dx + dy * dy + dz * dz > 0.25f;
        }

        bool SendPin(int i, const PinState& p, bool init) {
            Msg m;
            m.m_Kind = 0;
            m.m_A = i;
            m.m_B = p.m_Active ? 1 : 0;
            m.m_Init = init ? 1 : 0;
            m.m_Gen = g_OutGen.load(std::memory_order_relaxed);
            std::memcpy(m.m_Pos, p.m_Pos, sizeof(m.m_Pos));
            if (!g_Outgoing.Push(m))
                return false;
            s_Sent++;
            return true;
        }

        bool SendStamp(int op, int icon, const float* pos) {
            Msg m;
            m.m_Kind = 1;
            m.m_A = op;
            m.m_B = icon;
            std::memcpy(m.m_Pos, pos, sizeof(m.m_Pos));
            if (!g_Outgoing.Push(m))
                return false;
            s_Sent++;
            return true;
        }

        void Drain() {
            Msg m;
            while (g_Incoming.Pop(m)) {
            }
        }

        void Resync(const char* why) {
            if (s_KnownValid || s_PinsValid)
                Logging.Log("[botw-coop] gedeelde kaart : hersynchronisatie (%s)", why);
            s_KnownValid = false;
            s_PinsValid = false;
            s_ResendAll = true;
            s_ResendCursor = 0;
            s_Settle = 0;
        }

        /* Met drie of vier spelers stuurt ieder bij het begin zijn eigen spelden. Die van een ander die er zelf is slaan we
           over, anders kreeg de speld de kleur van wie hem doorgeeft. */
        bool OwnerSendsIt(const PinState& p) {
            if (!p.m_Active || !coop::players::Many())
                return false;
            const int owner = coop::pin_rules::Owner(p.m_Pos);
            return owner > 0 && owner != coop::players::g_Table.Own() && coop::players::g_Table.Has(owner);
        }

        /* Een derde of vierde speler kwam erbij : hij kent onze stempels en spelden nog niet. */
        void WelcomeNew() {
            static int s_Joins = 0;
            const int joins = coop::players::g_Table.Joins();
            if (joins == s_Joins)
                return;
            s_Joins = joins;
            if (!coop::players::Many())
                return;
            Logging.Log("[botw-coop] gedeelde kaart : er kwam een speler bij, stempels en spelden opnieuw verzonden");
            s_PinsValid = false;
            s_ResendAll = true;
            s_ResendCursor = 0;
        }

        bool PlacePartnerPin(int i, const PinState& want) {
            const float pos[3] = { coop::pin_rules::Mark(want.m_Pos[0]), coop::pin_rules::Mark(want.m_Pos[1], want.m_Owner), coop::pin_rules::Mark(want.m_Pos[2]) };
            return coop::game::PlaceMapPin(i, pos);
        }

        /* partner_pins=0 : zijn spelden weghalen, ook die uit de save. s_Pins gaat mee, dus hij krijgt geen « weggehaald ».
           Weer aan : zijn laatste spelden terugzetten waar wij zelf geen speld van die kleur hebben. */
        void ApplyPinChoice() {
            static bool s_Shown = true;
            const bool show = coop::config::g_PartnerPins.load(std::memory_order_relaxed);
            const bool again = show && !s_Shown;
            s_Shown = show;
            if (show && !again)
                return;
            for (int i = 0; i < PinCount; i++) {
                PinState p;
                if (!ReadPin(i, p))
                    continue;
                const bool theirs = p.m_Active && coop::pin_rules::IsMarked(p.m_Pos);
                if (again ? p.m_Active || !s_Theirs[i].m_Active : !theirs)
                    continue;
                const bool ok = again ? PlacePartnerPin(i, s_Theirs[i]) : coop::game::RemoveMapPin(i);
                PinState after;
                if (ReadPin(i, after))
                    s_Pins[i] = after;
                Logging.Log("[botw-coop] gedeelde kaart : speld %d van de partner %s -> %s", i, again ? "weer getoond" : "verborgen (partner_pins=0)",
                    ok ? "ok" : "MISLUKT");
            }
        }

        void ApplyIncoming() {
            Msg m;
            for (int n = 0; n < MaxApplyPerTick && g_Incoming.Pop(m); n++) {
                if (m.m_From == coop::session::g_LocalId || !std::isfinite(m.m_Pos[0]) || !std::isfinite(m.m_Pos[1])
                    || !std::isfinite(m.m_Pos[2]))
                    continue;
                if (m.m_Kind == 0) {
                    if (m.m_A < 0 || m.m_A >= PinCount)
                        continue;
                    PinState want;
                    want.m_Active = m.m_B != 0;
                    want.m_Owner = coop::players::g_Table.NumberOf(m.m_From);
                    std::memcpy(want.m_Pos, m.m_Pos, sizeof(want.m_Pos));
                    s_Theirs[m.m_A] = want;
                    if (!coop::config::g_PartnerPins.load(std::memory_order_relaxed)) {
                        Logging.Log("[botw-coop] gedeelde kaart : speld %d van speler %d niet getoond (partner_pins=0)", m.m_A, m.m_From);
                        continue;
                    }
                    PinState local;
                    if (!ReadPin(m.m_A, local))
                        continue;
                    if (m.m_Init != 0) {
                        /* A la connexion : on garde sa propre punaise, sauf si l'emetteur a le plus petit numero. */
                        if (!want.m_Active || (local.m_Active && m.m_From > coop::session::g_LocalId))
                            continue;
                    }
                    if (!PinChanged(local, want)) {
                        s_Pins[m.m_A] = local;
                        continue;
                    }
                    const bool ok = want.m_Active ? PlacePartnerPin(m.m_A, want) : coop::game::RemoveMapPin(m.m_A);
                    PinState after;
                    s_Pins[m.m_A] = ReadPin(m.m_A, after) ? after : want;
                    s_Applied++;
                    Logging.Log("[botw-coop] gedeelde kaart : pin %d van speler %d %s op (%.1f, %.1f, %.1f) -> %s, bits teruggelezen %s",
                        m.m_A, m.m_From, want.m_Active ? "geplaatst" : "weggehaald", static_cast<double>(want.m_Pos[0]),
                        static_cast<double>(want.m_Pos[1]), static_cast<double>(want.m_Pos[2]), ok ? "ok" : "MISLUKT",
                        after.m_Active ? "actief" : "inactief");
                } else {
                    if (m.m_B < StampIconFirst || m.m_B > StampIconLast)
                        continue;
                    static Entry cur[MaxStamps];
                    static std::uintptr_t objects[MaxStamps];
                    const int curN = ReadStamps(cur, objects);
                    if (curN < 0)
                        continue;
                    const int at = FindEntry(cur, curN, m.m_B, m.m_Pos);
                    if (m.m_A == 0) {
                        if (at < 0 && Buried(m.m_B, m.m_Pos)) {
                            /* Net weggehaald (hier of bij hem): een late « pose » zet hem niet terug. */
                            SendStamp(1, m.m_B, m.m_Pos);
                            continue;
                        }
                        if (at < 0) {
                            if (curN >= 99) {
                                Logging.Log("[botw-coop] gedeelde kaart : stempelreserve vol, stempel van speler %d genegeerd", m.m_From);
                                continue;
                            }
                            coop::game::AddMapStamp(m.m_B, m.m_Pos);
                            /* Relecture : seul un tampon vraiment pose compte comme connu (sinon on enverrait un retrait). */
                            const int afterN = ReadStamps(cur, objects);
                            const int placed = afterN < 0 ? -1 : FindEntry(cur, afterN, m.m_B, m.m_Pos);
                            if (placed < 0) {
                                Logging.Log("[botw-coop] gedeelde kaart : stempel %d van speler %d NIET geplaatst (reserve vol ?)", m.m_B, m.m_From);
                                continue;
                            }
                            s_Applied++;
                            if (s_Applied <= 40 || s_Applied % 100 == 0)
                                Logging.Log("[botw-coop] gedeelde kaart : stempel %d van speler %d geplaatst op (%.1f, %.1f, %.1f)", m.m_B, m.m_From,
                                    static_cast<double>(m.m_Pos[0]), static_cast<double>(m.m_Pos[1]), static_cast<double>(m.m_Pos[2]));
                            KnownAdd(m.m_B, cur[placed].m_Pos);
                            continue;
                        }
                        KnownAdd(m.m_B, cur[at].m_Pos);
                    } else {
                        if (at >= 0) {
                            coop::game::SetMapStampActive(objects[at], false);
                            s_Applied++;
                            Logging.Log("[botw-coop] gedeelde kaart : stempel %d verwijderd door speler %d", m.m_B, m.m_From);
                        }
                        const int k = FindEntry(s_Known, s_KnownN, m.m_B, m.m_Pos);
                        if (k >= 0)
                            KnownRemove(k);
                        Bury(m.m_B, m.m_Pos);
                    }
                }
            }
        }

        void SendChanges() {
            static Entry cur[MaxStamps];
            const int curN = ReadStamps(cur, nullptr);
            if (curN < 0) {
                Resync("reserve illisible");
                return;
            }
            bool matched[MaxStamps] = {};
            int sent = 0;
            /* Retraits : connus de l'autre, plus chez nous. */
            int removed = 0;
            for (int k = 0; k < s_KnownN; k++)
                if (FindEntry(cur, curN, s_Known[k].m_Icon, s_Known[k].m_Pos) < 0)
                    removed++;
            if (removed > MassRemoval) {
                /* Autre partie chargee, pas un joueur qui efface : on oublie sans rien retirer chez l'autre. */
                Resync("beaucoup de tampons disparus d'un coup");
                s_KnownN = 0;
                return;
            }
            for (int k = 0; k < s_KnownN && sent < MaxSendPerTick;) {
                if (FindEntry(cur, curN, s_Known[k].m_Icon, s_Known[k].m_Pos) >= 0) {
                    k++;
                    continue;
                }
                if (!SendStamp(1, s_Known[k].m_Icon, s_Known[k].m_Pos))
                    break;
                sent++;
                Bury(s_Known[k].m_Icon, s_Known[k].m_Pos);
                KnownRemove(k);
            }
            /* Poses : chez nous, pas encore chez l'autre. */
            for (int i = 0; i < curN; i++)
                matched[i] = FindEntry(s_Known, s_KnownN, cur[i].m_Icon, cur[i].m_Pos) >= 0;
            for (int i = 0; i < curN && sent < MaxSendPerTick; i++) {
                if (matched[i])
                    continue;
                if (!SendStamp(0, cur[i].m_Icon, cur[i].m_Pos))
                    break;
                sent++;
                KnownAdd(cur[i].m_Icon, cur[i].m_Pos);
            }
            /* Renvoi complet (il revient d'une absence ou d'un chargement) : tout, aussi ce qu'il devrait connaitre. */
            if (s_ResendAll) {
                for (; s_ResendCursor < curN && sent < MaxSendPerTick; s_ResendCursor++, sent++)
                    if (!SendStamp(0, cur[s_ResendCursor].m_Icon, cur[s_ResendCursor].m_Pos))
                        break;
                if (s_ResendCursor >= curN) {
                    s_ResendAll = false;
                    s_ResendCursor = 0;
                }
            }
            /* Punaises. A la connexion : toutes envoyees (init) avant de suivre les changements, sinon on reessaie. */
            /* In een minigame staat er een speld van de mod bij de volgende poort (minigame_track) : die is van niemand. */
            const bool guarded = coop::minigame_guard::Isolated();
            bool initOk = !guarded;
            for (int i = 0; i < PinCount; i++) {
                PinState p;
                if (guarded || !ReadPin(i, p))
                    continue;
                if (!s_PinsValid) {
                    if (p.m_Active && !OwnerSendsIt(p) && !SendPin(i, p, true)) {
                        initOk = false;
                        continue;
                    }
                    s_Pins[i] = p;
                } else if (PinChanged(p, s_Pins[i]) && SendPin(i, p, false)) {
                    Logging.Log("[botw-coop] gedeelde kaart : pin %d %s bij ons, verzonden", i, p.m_Active ? "geplaatst" : "weggehaald");
                    s_Pins[i] = p;
                }
            }
            s_PinsValid = s_PinsValid || initOk;
            if (const auto dropped = g_IncomingDropped.exchange(0))
                Logging.Log("[botw-coop] gedeelde kaart : %u ontvangen bericht(en) verloren, wachtrij vol", dropped);
            if (!s_KnownValid)
                Logging.Log("[botw-coop] gedeelde kaart : %d stempel(s) en %d pin(s), eerste verzending", curN, coop::game::MapPinCount());
            s_KnownValid = true;
        }

    }

    void OnFrame() {
        if (++s_Frames % EveryFrames != 0)
            return;
        if (!coop::config::g_MapShare) {
            Resync("reglage share_map=0");
            Drain();
            return;
        }
        /* Partenaire absent (deconnexion, ou simple chargement chez lui) : a son retour, on lui renvoie tout. Ses
           messages deja recus restent en file et sont appliques quand meme. */
        const bool partner = coop::session::g_Remote.IsActive();
        if (!partner && (s_KnownValid || s_PinsValid)) {
            Logging.Log("[botw-coop] gedeelde kaart : partner afwezig, volledige herzending bij zijn terugkeer");
            s_KnownValid = false;
            s_PinsValid = false;
            s_ResendAll = true;
            s_ResendCursor = 0;
            g_OutGen.fetch_add(1, std::memory_order_relaxed); /* punaises en attente perimees */
            for (PinState& p : s_Theirs)
                p = {}; /* bij zijn terugkeer stuurt hij zijn spelden opnieuw */
        }
        if (!coop::game::IsWorldReady()) {
            Resync("chargement");
            return;
        }
        if (s_Settle < SettleTicks) {
            s_Settle++;
            return;
        }
        /* Rien n'est change pendant que la carte est ouverte : les recus attendent (10 s au plus). */
        static int s_Deferred = 0;
        if (!coop::game::IsMapScreenOpen() || ++s_Deferred > 20) {
            if (s_Deferred > 20)
                Logging.Log("[botw-coop] gedeelde kaart : kaart nog steeds open na 10 s, toch toegepast");
            s_Deferred = 0;
            ApplyPinChoice();
            ApplyIncoming();
        }
        if (partner) {
            WelcomeNew();
            SendChanges();
        }
    }

    bool PinOwner(int i, float (&pos)[3], int& number) {
        PinState p;
        if (!coop::players::Many() || !ReadPin(i, p) || !p.m_Active)
            return false;
        number = coop::pin_rules::Owner(p.m_Pos);
        std::memcpy(pos, p.m_Pos, sizeof(pos));
        return number > 0 && number != coop::players::g_Table.Own();
    }

}
