#include "map_marker.hpp"
#include <cmath>
#include "input_inject.hpp"
#include "map_arrow.hpp"

#include "clock.hpp"
#include "config.hpp"
#include "game.hpp"
#include "session.hpp"

#include "lib.hpp"
#include <lib/log/logger_mgr.hpp>

#include <cstdint>
#include <cstring>

namespace coop::map_marker {

    namespace {

        /* Icone du tampon : 34 (d'apres botw-coop, reverse-engineering.md « Map stamps » : le menu
           des tampons place les icones 27 a 35 et 37 a 41 ; 36 n'est jamais dessinee). 34 = feuille :
           a l'installation, tools/build_coop_layout.py remplace ses textures par la fleche du joueur en
           orange (Pack/Bootup.pack genere) ; sans ce fichier, la feuille d'origine s'affiche. */
        constexpr int Icon = 34;
        constexpr int DotIcon = 35;              /* gemstempel, door build_coop_layout.py een oranje punt */
        constexpr std::uint32_t FlagActive = 0x10;
        constexpr std::uint32_t MarkBits = 0x5;  /* notre marque dans les 4 bits bas de chaque coordonnee */
        constexpr int EveryFrames = 30;          /* une fois par seconde */
        constexpr int MaxFailures = 5;

        std::uintptr_t s_Stamp = 0;
        /* Stempel die weggaat : eerst ver weg gezet, pas RetireFrames later uitgezet. De minimap tekende een
           stempel die in hetzelfde beeld werd verplaatst en uitgezet soms op zijn oude plek door (punt bleef staan
           aan de rand, 21-12-2026). */
        constexpr std::uint64_t RetireFrames = 8;
        std::uintptr_t s_Retiring = 0;
        std::uint64_t s_RetireAt = 0;
        std::uint64_t s_Frames = 0;
        bool s_Cleaned = false;
        int s_Failures = 0;
        int s_Moves = 0;

        float Mark(float v) {
            std::uint32_t b;
            std::memcpy(&b, &v, 4);
            b = (b & ~0xfu) | MarkBits;
            std::memcpy(&v, &b, 4);
            return v;
        }

        bool IsMarked(float v) {
            std::uint32_t b;
            std::memcpy(&b, &v, 4);
            return (b & 0xfu) == MarkBits;
        }

        bool IsOurs(const coop::game::MapStamp& s) {
            return (s.m_Flags & FlagActive) != 0 && (s.m_Icon == Icon || s.m_Icon == DotIcon) && IsMarked(s.m_Pos[0]) && IsMarked(s.m_Pos[1]) && IsMarked(s.m_Pos[2]);
        }

        /* Tampon n'importe ou dans la reserve qui porte notre marque (0 si aucun). */
        std::uintptr_t FindOurs(int& index, coop::game::MapStamp& found) {
            const int n = coop::game::MapStampCount();
            for (int i = 0; i < n; i++) {
                coop::game::MapStamp s;
                if (coop::game::ReadMapStamp(i, s) && IsOurs(s) && s.m_Object != s_Retiring) {
                    index = i;
                    found = s;
                    return s.m_Object;
                }
            }
            return 0;
        }

        /* Au chargement d'une partie : retire nos tampons restes dans la sauvegarde. */
        void CleanLeftovers() {
            const int n = coop::game::MapStampCount();
            if (n < 0)
                return;
            int removed = 0;
            for (int i = 0; i < n; i++) {
                coop::game::MapStamp s;
                if (coop::game::ReadMapStamp(i, s) && IsOurs(s) && coop::game::SetMapStampActive(s.m_Object, false))
                    removed++;
            }
            Logging.Log("[botw-coop] kaart : reserve van %d buffers, %d stempelbuffer(s) van de partner door een savegame achtergelaten verwijderd", n, removed);
            s_Cleaned = true;
        }

        /* Zet de stempel die weggaat echt uit (na RetireFrames beelden ver weg). */
        void FinishRetire() {
            if (s_Retiring == 0)
                return;
            const bool ok = coop::game::SetMapStampActive(s_Retiring, false);
            /* Relecture : le tampon doit avoir perdu le bit « actif ». */
            std::uint32_t flags = 0;
            const int n = coop::game::MapStampCount();
            for (int i = 0; i < n; i++) {
                coop::game::MapStamp s;
                if (coop::game::ReadMapStamp(i, s) && s.m_Object == s_Retiring)
                    flags = s.m_Flags;
            }
            Logging.Log("[botw-coop] kaart : oude stempel uitgezet -> %s, bits teruggelezen 0x%x", ok ? "ok" : "MISLUKT", flags);
            s_Retiring = 0;
        }

        void Remove(const char* why) {
            if (s_Stamp == 0)
                return;
            FinishRetire();
            /* Eerst ver weg zetten (buiten elke minimap), uitzetten gebeurt RetireFrames beelden later. */
            const float away[3] = { Mark(-20000.0f), Mark(0.0f), Mark(-20000.0f) };
            coop::game::SetMapStampPos(s_Stamp, away);
            s_Retiring = s_Stamp;
            s_RetireAt = s_Frames + RetireFrames;
            Logging.Log("[botw-coop] kaart : stempel van de partner weggezet (%s), wordt over %lu beelden uitgezet", why, RetireFrames);
            s_Stamp = 0;
        }

        float s_LoggedPos[3] = {};
        int s_ShownIcon = Icon;
        int s_WantIcon = Icon;

        float s_EdgeX = 0.0f, s_EdgeZ = 0.0f;   /* richting van Link naar de partner, als de punt aan de rand hoort */
        bool s_AtEdge = false;

        /* Elk beeld, ook met de kaart open : de pijl kijkt mee met de partner. De punt aan de rand is rond, die schuift
           alleen tot midden op de rand. */
        void TurnArrow() {
            if (s_Stamp != 0 && s_ShownIcon == DotIcon) {
                coop::map_arrow::SetEdge(s_AtEdge ? s_Stamp : 0, s_EdgeX, s_EdgeZ);
                return;
            }
            coop::session::Sample prev, last;
            std::uint64_t updates = 0;
            const bool arrow = s_Stamp != 0 && s_ShownIcon == Icon && coop::session::g_Remote.Snapshot(prev, last, updates);
            coop::map_arrow::Set(arrow ? s_Stamp : 0, last.m_Mtx[2], last.m_Mtx[10]);
        }

    }

    bool IsPartnerStamp(const coop::game::MapStamp& s) {
        return IsOurs(s);
    }

    void OnFrame() {
        /* Kaart open of in pauze : de stempel op de echte plek. Anders, als de partner verder dan EdgeMeters weg
           is : een punt aan de rand van de minimap in zijn richting (wens 20-12-2026 : niet uit de minimap
           verdwijnen). Pauze herkend aan het minuteur van de bloedmaan, dat in pauze stilstaat. */
        const auto nowMs = coop::clock::NowMs();
        const std::uint64_t minus = coop::input_inject::LastMinusMs();
        const bool mapKey = minus != 0 && nowMs - minus < 1500;
        static float s_Moon = -1.0f;
        static std::uint64_t s_MoonMoved = 0;
        if (coop::game::WorldState w; coop::game::ReadWorld(w) && w.m_BloodMoonTimer != s_Moon) {
            s_Moon = w.m_BloodMoonTimer;
            s_MoonMoved = nowMs;
        }
        const bool paused = mapKey || nowMs - s_MoonMoved > 400;
        static bool s_WasPaused = false;
        const bool flip = paused != s_WasPaused;
        s_WasPaused = paused;
        ++s_Frames;
        if (s_Retiring != 0) {
            if (!coop::game::IsWorldReady())
                s_Retiring = 0; /* laden : de reserve wordt opnieuw gelezen, de pointer telt niet meer */
            else if (s_Frames >= s_RetireAt)
                FinishRetire();
        }
        coop::map_arrow::SetUp(!paused);
        TurnArrow();
        if (!flip && !mapKey && s_Frames % (paused ? EveryFrames : 3) != 0)
            return;
        if (!coop::game::IsWorldReady()) {
            /* Chargement : le jeu recharge sa reserve depuis la sauvegarde, notre pointeur ne vaut plus rien. */
            s_Stamp = 0;
            s_Cleaned = false;
            return;
        }
        if (!s_Cleaned)
            CleanLeftovers();
        if (!coop::config::g_Map) {
            Remove("reglage map=0");
            return;
        }

        coop::session::Sample prev, last;
        std::uint64_t updates = 0;
        const bool partner = coop::session::g_Remote.IsActive() && coop::session::g_Remote.Snapshot(prev, last, updates)
            && coop::clock::NowMs() - last.m_TimeMs < 5000;
        if (!partner) {
            Remove("partenaire absent");
            return;
        }
        float px = last.m_Mtx[3], pz = last.m_Mtx[11];
        bool atEdge = false;
        const float EdgeMeters = static_cast<float>(coop::config::g_MinimapEdgeM);
        if (!paused) {
            coop::game::PlayerState me;
            if (coop::game::ReadPlayer(me) && me.m_PlayerActor != 0) {
                const float dx = px - me.m_Pos[0], dz = pz - me.m_Pos[2];
                const float d = std::sqrt(dx * dx + dz * dz);
                /* 10 m speling : niet steeds wisselen tussen pijl en punt rond de rand. De punt ligt altijd op de rand. */
                atEdge = d > (s_ShownIcon == DotIcon ? EdgeMeters - 10.0f : EdgeMeters);
                if (atEdge) {
                    s_EdgeX = dx / d;
                    s_EdgeZ = dz / d;
                    px = me.m_Pos[0] + dx / d * EdgeMeters;
                    pz = me.m_Pos[2] + dz / d * EdgeMeters;
                }
            }
        }
        s_AtEdge = atEdge;
        const float pos[3] = { Mark(px), Mark(last.m_Mtx[7]), Mark(pz) };

        /* Notre tampon peut avoir ete repris par le jeu (retire par le joueur dans le menu de la carte). */
        if (s_Stamp != 0) {
            const int n = coop::game::MapStampCount();
            bool still = false;
            for (int i = 0; i < n && !still; i++) {
                coop::game::MapStamp s;
                still = coop::game::ReadMapStamp(i, s) && s.m_Object == s_Stamp && IsOurs(s);
            }
            if (!still) {
                Logging.Log("[botw-coop] kaart : onze stempel is niet meer actief, hij wordt opnieuw geplaatst");
                s_Stamp = 0;
            }
        }

        if (s_Stamp == 0) {
            if (s_Failures >= MaxFailures)
                return;
            int index = -1;
            coop::game::MapStamp found;
            if (FindOurs(index, found) == 0 && coop::game::AddMapStamp(s_WantIcon, pos))
                FindOurs(index, found);
            if (found.m_Object == 0) {
                s_Failures++;
                Logging.Log("[botw-coop] kaart : stempel van de partner niet geplaatst (reserve vol of onleesbaar), poging %d/%d", s_Failures, MaxFailures);
                return;
            }
            s_Failures = 0;
            s_Stamp = found.m_Object;
            s_ShownIcon = found.m_Icon;
            Logging.Log("[botw-coop] kaart : stempel van de partner J%d geplaatst, reserve nr.%d, icoon %d, bits 0x%x, op (%.1f, %.1f, %.1f)",
                coop::session::g_Remote.Id(), index, found.m_Icon, found.m_Flags, static_cast<double>(found.m_Pos[0]),
                static_cast<double>(found.m_Pos[1]), static_cast<double>(found.m_Pos[2]));
            return;
        }

        coop::game::SetMapStampPos(s_Stamp, pos);
        /* Ander icoon : het veld overschrijven veranderde het beeld niet (essai 20-12-2026). De stempel wordt
           weggehaald en de volgende ronde opnieuw geplaatst met het juiste icoon. */
        if (const int want = atEdge ? DotIcon : Icon; want != s_ShownIcon) {
            s_WantIcon = want;
            Remove(atEdge ? "buiten de minimap : punt aan de rand" : "dichtbij : pijl");
            s_Stamp = 0;
            return;
        }
        const float jx = pos[0] - s_LoggedPos[0], jy = pos[1] - s_LoggedPos[1], jz = pos[2] - s_LoggedPos[2];
        const bool bigMove = jx * jx + jy * jy + jz * jz > 50.0f * 50.0f;
        if (s_Moves++ % 300 == 0 || bigMove) {
            int index = -1;
            coop::game::MapStamp s;
            FindOurs(index, s);
            std::memcpy(s_LoggedPos, pos, sizeof(s_LoggedPos));
            Logging.Log("[botw-coop] kaart : stempel van de partner verplaatst (nr.%d), teruggelezen op (%.1f, %.1f, %.1f), bits 0x%x", s_Moves,
                static_cast<double>(s.m_Pos[0]), static_cast<double>(s.m_Pos[1]), static_cast<double>(s.m_Pos[2]), s.m_Flags);
        }
    }

}
