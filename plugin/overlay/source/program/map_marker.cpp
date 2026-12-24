#include "map_marker.hpp"
#include <cmath>
#include "input_inject.hpp"
#include "map_arrow.hpp"
#include "map_share.hpp"

#include "clock.hpp"
#include "config.hpp"
#include "game.hpp"
#include "players.hpp"

#include "lib.hpp"
#include <lib/log/logger_mgr.hpp>

#include <cstdint>
#include <cstdio>
#include <cstring>

namespace coop::map_marker {

    namespace {

        /* Icone du tampon : 34 (d'apres botw-coop, reverse-engineering.md « Map stamps » : le menu
           des tampons place les icones 27 a 35 et 37 a 41 ; 36 n'est jamais dessinee). 34 = feuille :
           a l'installation, tools/build_coop_layout.py remplace ses textures par la fleche du joueur en
           orange (Pack/Bootup.pack genere) ; sans ce fichier, la feuille d'origine s'affiche. De kleur per
           speler komt er bij het tekenen op (map_arrow). */
        constexpr int Icon = 34;
        constexpr int DotIcon = 35;              /* gemstempel, door build_coop_layout.py een oranje punt */
        constexpr std::uint32_t FlagActive = 0x10;
        constexpr std::uint32_t MarkBits = 0x5;  /* notre marque dans les 4 bits bas de chaque coordonnee */
        constexpr int EveryFrames = 30;          /* une fois par seconde */
        constexpr int MaxFailures = 5;

        /* Stempel die weggaat : eerst ver weg gezet, pas RetireFrames later uitgezet. De minimap tekende een
           stempel die in hetzelfde beeld werd verplaatst en uitgezet soms op zijn oude plek door (punt bleef staan
           aan de rand, 21-12-2026). */
        constexpr std::uint64_t RetireFrames = 8;

        /* Een stempel van ons op de kaart. Vak 0..2 : de andere speler in dat vak van players::g_Table ; daarna een punt onder
           elke kaartspeld van een ander (alleen met drie of vier spelers : van wie hij is). */
        struct Marker {
            int m_Slot = 0;                  /* map_arrow */
            std::uintptr_t m_Stamp = 0;
            std::uintptr_t m_Retiring = 0;
            std::uint64_t m_RetireAt = 0;
            int m_ShownIcon = Icon;
            int m_WantIcon = Icon;
            int m_Failures = 0;
            int m_Moves = 0;
            bool m_AtEdge = false;
            float m_LoggedPos[3] = {};
            char m_Name[16] = {};            /* voor de log */
        };
        constexpr int PinDots = coop::map_share::PinCount;
        constexpr int Markers = coop::players::Max + PinDots;
        static_assert(Markers <= coop::map_arrow::Stamps);
        Marker s_Markers[Markers];

        std::uint64_t s_Frames = 0;
        bool s_Cleaned = false;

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

        bool Tracked(std::uintptr_t stamp) {
            for (const Marker& m : s_Markers)
                if (stamp == m.m_Stamp || stamp == m.m_Retiring)
                    return true;
            return false;
        }

        /* Onze stempels in de reserve, een keer per ronde gelezen. */
        struct Reserve {
            coop::game::MapStamp m_List[2 * Markers];
            int m_Index[2 * Markers] = {};
            int m_Count = 0;

            void Read() {
                m_Count = 0;
                const int n = coop::game::MapStampCount();
                for (int i = 0; i < n && m_Count < 2 * Markers; i++)
                    if (coop::game::ReadMapStamp(i, m_List[m_Count]) && IsOurs(m_List[m_Count]))
                        m_Index[m_Count++] = i;
            }

            /* stamp 0 : een stempel van ons die bij geen vak hoort. */
            int Find(std::uintptr_t stamp) const {
                for (int i = 0; i < m_Count; i++)
                    if (stamp != 0 ? m_List[i].m_Object == stamp : !Tracked(m_List[i].m_Object))
                        return i;
                return -1;
            }
        };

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
        void FinishRetire(Marker& m) {
            if (m.m_Retiring == 0)
                return;
            const bool ok = coop::game::SetMapStampActive(m.m_Retiring, false);
            /* Relecture : le tampon doit avoir perdu le bit « actif ». */
            std::uint32_t flags = 0;
            const int n = coop::game::MapStampCount();
            for (int i = 0; i < n; i++) {
                coop::game::MapStamp s;
                if (coop::game::ReadMapStamp(i, s) && s.m_Object == m.m_Retiring)
                    flags = s.m_Flags;
            }
            Logging.Log("[botw-coop] kaart : oude stempel van %s uitgezet -> %s, bits teruggelezen 0x%x", m.m_Name, ok ? "ok" : "MISLUKT", flags);
            m.m_Retiring = 0;
        }

        void Remove(Marker& m, const char* why) {
            if (m.m_Stamp == 0)
                return;
            FinishRetire(m);
            /* Eerst ver weg zetten (buiten elke minimap), uitzetten gebeurt RetireFrames beelden later. */
            const float away[3] = { Mark(-20000.0f), Mark(0.0f), Mark(-20000.0f) };
            coop::game::SetMapStampPos(m.m_Stamp, away);
            m.m_Retiring = m.m_Stamp;
            m.m_RetireAt = s_Frames + RetireFrames;
            Logging.Log("[botw-coop] kaart : stempel van %s weggezet (%s), wordt over %lu beelden uitgezet", m.m_Name, why, RetireFrames);
            m.m_Stamp = 0;
        }

        coop::game::MinimapView s_View;   /* dit beeld */
        float s_ViewNow = 0.0f;           /* zicht van de minimap in meter, met de zoom van nu */
        float s_ViewSafe = 0.0f;          /* de kleinste van nu en waar hij heen zoomt : daarbinnen wordt de stempel altijd getekend */

        /* Zicht van de minimap ; onleesbaar : de vaste afstand van vroeger (minimap_edge=). */
        void ReadView() {
            if (!coop::game::ReadMinimapView(s_View))
                s_View = {};
            const auto meters = [](float scale) { return coop::map_arrow::ViewMeters(s_View.m_Radius, s_View.m_Pane, scale, s_View.m_Base); };
            s_ViewNow = meters(s_View.m_Scale);
            const float target = meters(s_View.m_Target);
            s_ViewSafe = target > 0.0f && target < s_ViewNow ? target : s_ViewNow;
            if (s_ViewNow <= 0.0f) {
                s_View.m_Radius = 79.0f;
                s_View.m_Pane = 0.9f;
                s_ViewNow = s_ViewSafe = static_cast<float>(coop::config::g_MinimapEdgeM) / coop::map_arrow::DotFrom;
            }
        }

        /* Hoort hij als punt aan de rand ? Zo ja : (px, pz) wordt de plek van de stempel, in zijn richting binnen het zicht. */
        bool ToEdge(const Marker& m, float& px, float& pz, float& distance) {
            coop::game::PlayerState me;
            distance = -1.0f;
            if (!coop::game::ReadPlayer(me) || me.m_PlayerActor == 0)
                return false;
            const float dx = px - me.m_Pos[0], dz = pz - me.m_Pos[2];
            distance = std::sqrt(dx * dx + dz * dz);
            if (!(distance > s_ViewSafe * (m.m_ShownIcon == DotIcon ? coop::map_arrow::DotUntil : coop::map_arrow::DotFrom)))
                return false;
            const float at = s_ViewSafe * coop::map_arrow::DotStampAt / distance;
            px = me.m_Pos[0] + dx * at;
            pz = me.m_Pos[2] + dz * at;
            return true;
        }

        /* Met meer spelers : van de dichtstbijzijnde in de tabel. */
        void LogView(const Marker& m, bool atEdge, float distance, std::uint64_t now) {
            static float s_Target = -1.0f;
            static bool s_Edge = false;
            static std::uint64_t s_At = 0;
            const bool changed = s_View.m_Target != s_Target || atEdge != s_Edge;
            if (now - s_At < (changed ? 1000u : 30000u))
                return;
            s_Target = s_View.m_Target;
            s_Edge = atEdge;
            s_At = now;
            Logging.Log("[botw-coop] minimap : schaal %.3f (gaat naar %.3f), zicht %.0f m, straal %.1f, %s op %.0f m -> %s",
                static_cast<double>(s_View.m_Scale), static_cast<double>(s_View.m_Target), static_cast<double>(s_ViewNow),
                static_cast<double>(s_View.m_Radius), m.m_Name, static_cast<double>(distance), atEdge ? "punt op de rand" : "pijl op zijn plek");
        }

        /* De speler in dit vak, met een verse plek in deze scene. */
        bool ReadSpot(int slot, coop::players::Spot& spot) {
            char stage[64];
            return coop::game::ReadStageKey(stage) && stage[0] != '\0'
                && coop::players::g_Table.SpotAt(slot, stage, coop::clock::NowMs(), spot);
        }

        std::uint32_t ColorOfSlot(int slot) {
            coop::players::Info info;
            coop::players::g_Table.At(slot, info);
            return coop::players::ColorOf(info.m_Number);
        }

        /* Elk beeld, ook met de kaart open : de pijl kijkt mee met de speler. De punt is rond : die draait niet, maar gaat naar de
           rand en volgt Link en de zoom elk beeld. */
        void TurnArrow(Marker& m, bool minimap) {
            coop::players::Spot spot;
            const bool known = m.m_Stamp != 0 && ReadSpot(m.m_Slot, spot);
            const auto color = ColorOfSlot(m.m_Slot);
            if (m.m_Stamp != 0 && m.m_ShownIcon == DotIcon) {
                const bool edge = minimap && m.m_AtEdge;
                float distance = 0.0f;
                if (edge && known && ToEdge(m, spot.m_Pos[0], spot.m_Pos[2], distance)) {
                    for (float& v : spot.m_Pos)
                        v = Mark(v);
                    coop::game::SetMapStampPos(m.m_Stamp, spot.m_Pos);
                }
                coop::map_arrow::SetDot(m.m_Slot, m.m_Stamp, edge, color);
                return;
            }
            coop::map_arrow::SetArrow(m.m_Slot, known ? m.m_Stamp : 0, spot.m_Forward[0], spot.m_Forward[1], color);
        }

        /* Stempel met icoon op pos (al gemerkt) ; onwaar : hij staat er (nog) niet. */
        bool Place(Marker& m, Reserve& reserve, int icon, const float pos[3], const char* change) {
            /* Notre tampon peut avoir ete repris par le jeu (retire par le joueur dans le menu de la carte). */
            if (m.m_Stamp != 0 && reserve.Find(m.m_Stamp) < 0) {
                Logging.Log("[botw-coop] kaart : stempel van %s is niet meer actief, hij wordt opnieuw geplaatst", m.m_Name);
                m.m_Stamp = 0;
            }
            if (m.m_Stamp == 0) {
                if (m.m_Failures >= MaxFailures)
                    return false;
                int at = reserve.Find(0);
                if (at < 0 && coop::game::AddMapStamp(m.m_WantIcon, pos)) {
                    reserve.Read();
                    at = reserve.Find(0);
                }
                if (at < 0) {
                    m.m_Failures++;
                    Logging.Log("[botw-coop] kaart : stempel van %s niet geplaatst (reserve vol of onleesbaar), poging %d/%d", m.m_Name, m.m_Failures, MaxFailures);
                    return false;
                }
                const auto& found = reserve.m_List[at];
                m.m_Failures = 0;
                m.m_Stamp = found.m_Object;
                m.m_ShownIcon = found.m_Icon;
                Logging.Log("[botw-coop] kaart : stempel van %s geplaatst, reserve nr.%d, icoon %d, bits 0x%x, op (%.1f, %.1f, %.1f)",
                    m.m_Name, reserve.m_Index[at], found.m_Icon, found.m_Flags, static_cast<double>(found.m_Pos[0]),
                    static_cast<double>(found.m_Pos[1]), static_cast<double>(found.m_Pos[2]));
                return false;
            }
            coop::game::SetMapStampPos(m.m_Stamp, pos);
            /* Ander icoon : het veld overschrijven veranderde het beeld niet (essai 20-12-2026). De stempel wordt
               weggehaald en de volgende ronde opnieuw geplaatst met het juiste icoon. */
            m.m_WantIcon = icon;
            if (icon != m.m_ShownIcon) {
                Remove(m, change);
                return false;
            }
            return true;
        }

        void ShowPlayer(Marker& m, Reserve& reserve, bool paused, std::uint64_t now) {
            coop::players::Info info;
            coop::players::Spot spot;
            if (coop::players::g_Table.At(m.m_Slot, info))
                std::snprintf(m.m_Name, sizeof(m.m_Name), info.m_Number > 0 ? "P%d" : "J%d", info.m_Number > 0 ? info.m_Number : info.m_Id);
            if (!ReadSpot(m.m_Slot, spot)) {
                Remove(m, "partenaire absent");
                return;
            }
            bool atEdge = false;
            if (!paused) {
                float distance = 0.0f;
                atEdge = ToEdge(m, spot.m_Pos[0], spot.m_Pos[2], distance);
                static int s_LogSlot = 0;
                coop::players::Info other;
                if (m.m_Slot == s_LogSlot || !coop::players::g_Table.At(s_LogSlot, other)) {
                    s_LogSlot = m.m_Slot;
                    LogView(m, atEdge, distance, now);
                }
            }
            m.m_AtEdge = atEdge;
            const float pos[3] = { Mark(spot.m_Pos[0]), Mark(spot.m_Pos[1]), Mark(spot.m_Pos[2]) };
            if (!Place(m, reserve, atEdge ? DotIcon : Icon, pos, atEdge ? "buiten de minimap : punt aan de rand" : "dichtbij : pijl"))
                return;
            const float jx = pos[0] - m.m_LoggedPos[0], jy = pos[1] - m.m_LoggedPos[1], jz = pos[2] - m.m_LoggedPos[2];
            const bool bigMove = jx * jx + jy * jy + jz * jz > 50.0f * 50.0f;
            if (m.m_Moves++ % 300 == 0 || bigMove) {
                reserve.Read();
                const int at = reserve.Find(m.m_Stamp);
                const coop::game::MapStamp s = at >= 0 ? reserve.m_List[at] : coop::game::MapStamp {};
                std::memcpy(m.m_LoggedPos, pos, sizeof(m.m_LoggedPos));
                Logging.Log("[botw-coop] kaart : stempel van %s verplaatst (nr.%d), teruggelezen op (%.1f, %.1f, %.1f), bits 0x%x", m.m_Name, m.m_Moves,
                    static_cast<double>(s.m_Pos[0]), static_cast<double>(s.m_Pos[1]), static_cast<double>(s.m_Pos[2]), s.m_Flags);
            }
        }

        /* Punt in de kleur van de speler onder zijn kaartspeld. */
        void ShowPinDot(Marker& m, Reserve& reserve) {
            const int pin = m.m_Slot - coop::players::Max;
            float pos[3];
            int number = 0;
            std::snprintf(m.m_Name, sizeof(m.m_Name), "speld %d", pin & 0xff);
            if (!coop::map_share::PinOwner(pin, pos, number)) {
                Remove(m, "speld weg of van onszelf");
                return;
            }
            m.m_WantIcon = DotIcon;
            for (float& v : pos)
                v = Mark(v);
            if (Place(m, reserve, DotIcon, pos, "punt"))
                coop::map_arrow::SetDot(m.m_Slot, m.m_Stamp, false, coop::players::ColorOf(number));
        }

    }

    bool IsPartnerStamp(const coop::game::MapStamp& s) {
        return IsOurs(s);
    }

    void OnFrame() {
        /* Kaart open of in pauze : de stempel op de echte plek. Anders, als de partner buiten het zicht van de minimap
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
        ReadView();
        const bool paused = mapKey || nowMs - s_MoonMoved > 400 || s_View.m_Large;
        static bool s_WasPaused = false;
        const bool flip = paused != s_WasPaused;
        s_WasPaused = paused;
        ++s_Frames;
        const bool ready = coop::game::IsWorldReady();
        coop::map_arrow::SetUp(!paused);
        coop::map_arrow::SetView(s_View.m_Radius, s_View.m_Pane);
        for (int i = 0; i < Markers; i++) {
            Marker& m = s_Markers[i];
            m.m_Slot = i;
            if (m.m_Retiring != 0) {
                if (!ready)
                    m.m_Retiring = 0; /* laden : de reserve wordt opnieuw gelezen, de pointer telt niet meer */
                else if (s_Frames >= m.m_RetireAt)
                    FinishRetire(m);
            }
            if (!ready || m.m_Stamp == 0)
                coop::map_arrow::SetArrow(i, 0, 0.0f, 0.0f, 0); /* laden : onze stempel telt niet meer */
            else if (i < coop::players::Max)
                TurnArrow(m, !paused);
        }
        if (!flip && !mapKey && s_Frames % (paused ? EveryFrames : 3) != 0)
            return;
        if (!ready) {
            /* Chargement : le jeu recharge sa reserve depuis la sauvegarde, notre pointeur ne vaut plus rien. */
            for (Marker& m : s_Markers)
                m.m_Stamp = 0;
            s_Cleaned = false;
            return;
        }
        if (!s_Cleaned)
            CleanLeftovers();
        const bool shown = coop::config::g_Map && coop::config::g_PartnerIcon.load(std::memory_order_relaxed);
        static Reserve s_Reserve;
        s_Reserve.Read();
        for (int i = 0; i < Markers; i++) {
            if (!shown)
                Remove(s_Markers[i], "partner_icon=0");
            else if (i < coop::players::Max)
                ShowPlayer(s_Markers[i], s_Reserve, paused, nowMs);
            else
                ShowPinDot(s_Markers[i], s_Reserve);
        }
    }

}
