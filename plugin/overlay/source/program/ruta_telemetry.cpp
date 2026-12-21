#include "ruta_telemetry.hpp"

#if defined(COOP_TEST_RUTA) && defined(COOP_REMOTE_PAD)

#include "anim_state.hpp"
#include "clock.hpp"
#include "cutscene.hpp"
#include "flags.hpp"
#include "game.hpp"
#include <lib/log/logger_mgr.hpp>
#include <lib/util/sys/modules.hpp>

#include <charconv>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <string_view>

namespace coop::ruta_telemetry {
    namespace {
        struct Camera {
            float m_View[12] = {};
            float m_Fovy = 0.0f;
            float m_Aspect = 0.0f;
        };

        template <typename T>
        bool Read(std::uintptr_t address, T& out) {
            if (!coop::game::CanReadMemory(address, sizeof(out)))
                return false;
            std::memcpy(&out, reinterpret_cast<const void*>(address), sizeof(out));
            return true;
        }

        bool ReadCamera(Camera& out) {
            // Version 1.9.0. Le singleton contient le premier viewport à +0x28.
            // Les accesseurs de 0x10ed800 et 0xeb2a34 donnent le sélecteur et la matrice de vue.
            const auto base = exl::util::GetMainModuleInfo().m_Total.m_Start;
            std::uintptr_t manager = 0, projectionVtable = 0, view = 0;
            unsigned index = 0;
            if (!Read(base + 0x1e39d10, manager) || manager == 0
                    || !Read(manager + 0x38, projectionVtable) || projectionVtable != base + 0x1d05380
                    || !Read(manager + 0x104, index) || index >= 2
                    || !Read(manager + 0x108 + index * sizeof(view), view) || view == 0
                    || !Read(view + 8, out.m_View) || !Read(view + 0x74, out.m_Fovy)
                    || !Read(manager + 0xe8, out.m_Aspect))
                return false;
            if (!(out.m_Fovy > 0.15f && out.m_Fovy < 2.7f && out.m_Aspect > 0.5f && out.m_Aspect < 4.0f))
                return false;
            for (float value : out.m_View)
                if (!std::isfinite(value))
                    return false;
            for (int row = 0; row < 12; row += 4) {
                const float norm = out.m_View[row] * out.m_View[row]
                    + out.m_View[row + 1] * out.m_View[row + 1] + out.m_View[row + 2] * out.m_View[row + 2];
                if (std::fabs(norm - 1.0f) > 0.03f)
                    return false;
            }
            return true;
        }

        struct Line : Packet {

            void Append(std::string_view value) {
                if (value.size() > sizeof(m_Text) - m_Size)
                    return;
                std::memcpy(m_Text + m_Size, value.data(), value.size());
                m_Size += value.size();
            }

            void Put(char value) {
                if (m_Size < sizeof(m_Text))
                    m_Text[m_Size++] = value;
            }

            template <typename T>
            void Write(T value, char separator = ' ', int base = 10) {
                Put(separator);
                const auto result = std::to_chars(m_Text + m_Size, m_Text + sizeof(m_Text), value, base);
                if (result.ec == std::errc{})
                    m_Size = result.ptr - m_Text;
            }

            void Float(float value, char separator = ' ') {
                // Les valeurs de position et de projection sont exprimées en cent-millièmes.
                const double scaled = static_cast<double>(value) * 100000;
                Write(std::isfinite(scaled) && std::fabs(scaled) < 1.0e12
                    ? static_cast<std::int64_t>(scaled) : std::int64_t{0}, separator);
            }
        };

        bool Collect(const coop::game::ActorInfo& info, void* context) {
            if (info.m_Name == nullptr || std::strncmp(info.m_Name, "RemainsWater", 12) != 0)
                return false;
            const bool bullet = std::strstr(info.m_Name, "Bullet") != nullptr;
            const bool weakPoint = std::strstr(info.m_Name, "WeakPoint") != nullptr;
            if ((!bullet && !weakPoint) || coop::game::GetActorState(info.m_Actor) != 1)
                return false;
            for (float value : info.m_Pos)
                if (!std::isfinite(value) || std::fabs(value) >= 10000.0f)
                    return false;
            auto& line = *static_cast<Line*>(context);
            if (sizeof(line.m_Text) - line.m_Size < 64)
                return true;
            // Point faible : la position de l'acteur est la base ; l'orbe a toucher porte le corps principal
            // (Actor::mMainBody, +0x190). Publie « V » avec la position du corps quand elle se lit, sinon « W ».
            float pos[3] = {info.m_Pos[0], info.m_Pos[1], info.m_Pos[2]};
            char kind = bullet ? 'B' : 'W';
            if (weakPoint) {
                std::uintptr_t body = 0;
                float mtx[12];
                if (Read(info.m_Actor + 0x190, body) && body != 0 && coop::game::GetBodyTransform(body, mtx)
                        && std::isfinite(mtx[3]) && std::isfinite(mtx[7]) && std::isfinite(mtx[11])
                        && std::fabs(mtx[3] - pos[0]) < 30.0f && std::fabs(mtx[7] - pos[1]) < 30.0f
                        && std::fabs(mtx[11] - pos[2]) < 30.0f) {
                    pos[0] = mtx[3];
                    pos[1] = mtx[7];
                    pos[2] = mtx[11];
                    kind = 'V';
                }
            }
            line.Put(' ');
            line.Put(kind);
            line.Write(info.m_Actor, ',', 16);
            for (float value : pos)
                line.Float(value, ',');
            return false;
        }

        /*
         * Mode combat (hors approche de Ruta) : ennemis proches pour le pilote de visee generique
         * (tools/combat_aim.py). Enregistrement « E,<cle>,x,y,z,vie,viemax » : cle = hachage de carte
         * (0 pour un ennemi cree en jeu : adresse tronquee), position du corps principal quand elle se
         * lit (Fleaux et Ganon flottent au-dessus de la base de l'acteur), sinon celle de l'acteur.
         * Lecture seule : aucune vie n'est ecrite.
         */
        struct EnemySeen {
            std::uintptr_t m_Actor = 0;
            std::uint32_t m_Key = 0;
            float m_Pos[3] = {};
            float m_Dist2 = 0.0f;
            int m_Life = -1, m_MaxLife = -1;
        };
        struct EnemyScan {
            float m_Player[3] = {};
            EnemySeen m_Seen[16];
            int m_Count = 0;
            std::uintptr_t m_Beast = 0; /* Enemy_GanonBeast, a toute distance */
        };
        constexpr float EnemyRadius = 120.0f;

        /*
         * Points faibles de la Bete du Fleau : corps de sa physique (Physics/GanonBeast.bphysics) nommes WeakPoint00 a
         * WeakPoint16, WeakPointLast, WeakPoint_EyeLid. Indice publie : 0..16, 17 (Last), 18 (EyeLid).
         */
        struct WeakScan {
            float m_Pos[19][3] = {};
            std::uintptr_t m_Body[19] = {};
            float m_Rot[19][9] = {}; /* rotation 3x3 du corps (lignes de la matrice monde) */
            std::uint32_t m_Found = 0; /* bit par indice */
            std::uint32_t m_HasRot = 0; /* bit par indice : m_Rot valide */
            int m_Logged = 0;
        };

        int WeakIndex(const char* name) {
            if (std::strncmp(name, "WeakPoint", 9) != 0)
                return -1;
            const char* rest = name + 9;
            if (std::strcmp(rest, "Last") == 0)
                return 17;
            if (std::strcmp(rest, "_EyeLid") == 0)
                return 18;
            if (rest[0] >= '0' && rest[0] <= '9' && rest[1] >= '0' && rest[1] <= '9' && rest[2] == '\0') {
                const int n = (rest[0] - '0') * 10 + (rest[1] - '0');
                return n <= 16 ? n : -1;
            }
            return -1;
        }

        bool CollectWeakBody(std::uintptr_t body, const char* name, void* user) {
            auto& scan = *static_cast<WeakScan*>(user);
            static int s_NameLogs = 0;
            if (s_NameLogs < 80) {
                ++s_NameLogs;
                Logging.Log("[botw-coop] test : lichaam van het Beest %lx \"%s\" vlaggen %lx", static_cast<unsigned long>(body), name,
                    static_cast<unsigned long>(coop::game::GetBodyFlags(body)));
            }
            const int index = WeakIndex(name);
            if (index < 0)
                return false;
            /* Position par le chemin du jeu (getGanonBeastWeakPointPos -> RigidBody::getPosition, ganon16 : aucune
               touche en visant la matrice). La matrice reste lue pour comparer les deux lectures dans le journal. */
            float pos[3];
            if (!coop::game::GetBodyPosition(body, pos))
                return false;
            float mtx[12];
            scan.m_HasRot &= ~(1u << index);
            if (coop::game::GetBodyTransform(body, mtx)) {
                bool finite = true;
                for (int r = 0; r < 3; ++r)
                    for (int c = 0; c < 3; ++c) {
                        scan.m_Rot[index][r * 3 + c] = mtx[r * 4 + c];
                        finite = finite && std::isfinite(mtx[r * 4 + c]) && std::fabs(mtx[r * 4 + c]) <= 1.01f;
                    }
                if (finite)
                    scan.m_HasRot |= 1u << index;
                const float d =std::fabs(mtx[3] - pos[0]) + std::fabs(mtx[7] - pos[1]) + std::fabs(mtx[11] - pos[2]);
                static int s_DiffLogs = 0;
                if (d > 0.5f && s_DiffLogs < 40) {
                    ++s_DiffLogs;
                    Logging.Log("[botw-coop] test : zwak punt %d positie (%.1f, %.1f, %.1f), matrix (%.1f, %.1f, %.1f)", index,
                        static_cast<double>(pos[0]), static_cast<double>(pos[1]), static_cast<double>(pos[2]),
                        static_cast<double>(mtx[3]), static_cast<double>(mtx[7]), static_cast<double>(mtx[11]));
                }
            }
            scan.m_Pos[index][0] = pos[0];
            scan.m_Pos[index][1] = pos[1];
            scan.m_Pos[index][2] = pos[2];
            scan.m_Body[index] = body;
            scan.m_Found |= 1u << index;
            return false;
        }

        /* Polaris : seules les pièces métalliques reconnues, près du joueur.
           L'identité de l'acteur reste stable pendant la prise et la montée du corps. */
        struct MetalScan {
            Line* m_Line;
            const float* m_Player;
            int m_Count = 0;
        };

        bool CollectMetal(const coop::game::ActorInfo& info, void* context) {
            const char* name = info.m_Name;
            if (name == nullptr || (std::strcmp(name, "SiteBossSwordIronPile") != 0 &&
                    (std::strncmp(name, "DgnObj_", 7) != 0 ||
                     (!std::strstr(name, "Iron") && !std::strstr(name, "Magnet")))))
                return false;
            auto& scan = *static_cast<MetalScan*>(context);
            float pos[3] = {info.m_Pos[0], info.m_Pos[1], info.m_Pos[2]};
            float distance2 = 0.0f;
            for (int i = 0; i < 3; ++i) {
                if (!std::isfinite(pos[i]) || std::fabs(pos[i]) >= 10000.0f)
                    return false;
                const float delta = pos[i] - scan.m_Player[i];
                distance2 += delta * delta;
            }
            if (distance2 > 32.0f * 32.0f || coop::game::GetActorState(info.m_Actor) != 1)
                return false;
            auto& line = *scan.m_Line;
            const auto length = std::strlen(name);
            if (length > 46)
                return false;
            if (scan.m_Count >= 5 || sizeof(line.m_Text) - line.m_Size < 96 + 180)
                return true;
            std::uintptr_t body = 0;
            float mtx[12];
            if (Read(info.m_Actor + 0x190, body) && body != 0 && coop::game::GetBodyTransform(body, mtx)
                    && std::isfinite(mtx[3]) && std::isfinite(mtx[7]) && std::isfinite(mtx[11])
                    && std::fabs(mtx[3] - pos[0]) < 30.0f && std::fabs(mtx[7] - pos[1]) < 30.0f
                    && std::fabs(mtx[11] - pos[2]) < 30.0f) {
                pos[0] = mtx[3];
                pos[1] = mtx[7];
                pos[2] = mtx[11];
            }
            line.Append(" M");
            line.Write(info.m_Actor, ',', 16);
            for (float value : pos)
                line.Float(value, ',');
            line.Put(',');
            line.Append(std::string_view(name, length));
            ++scan.m_Count;
            return false;
        }

        bool CollectEnemy(const coop::game::ActorInfo& info, void* context) {
            if (info.m_Name == nullptr || std::strncmp(info.m_Name, "Enemy_", 6) != 0)
                return false;
            /* Points faibles de la Bete (Enemy_GanonBeast_WeakPoint) : absents des releves de ganon14.
               Leur position d'acteur peut rester a l'origine pendant que le corps suit la Bete : on prend
               alors le corps sans exiger qu'il soit a moins de 30 m de l'acteur, et on journalise les
               premiers vus (etat, acteur, corps) pour savoir ce qui les ecartait. */
            const bool beast = std::strcmp(info.m_Name, "Enemy_GanonBeast") == 0;
            const bool beastWeakPoint = std::strcmp(info.m_Name, "Enemy_GanonBeast_WeakPoint") == 0;
            const int state = coop::game::GetActorState(info.m_Actor);
            std::uintptr_t body = 0;
            float mtx[12];
            const bool haveBody = Read(info.m_Actor + 0x190, body) && body != 0 && coop::game::GetBodyTransform(body, mtx)
                && std::isfinite(mtx[3]) && std::isfinite(mtx[7]) && std::isfinite(mtx[11]);
            if (beastWeakPoint) {
                static std::uint32_t s_WeakLogs = 0;
                if (s_WeakLogs < 24) {
                    ++s_WeakLogs;
                    Logging.Log("[botw-coop] test : zwak punt %lx status %d acteur (%.1f, %.1f, %.1f) lichaam %s (%.1f, %.1f, %.1f)",
                        static_cast<unsigned long>(info.m_Actor), state, static_cast<double>(info.m_Pos[0]),
                        static_cast<double>(info.m_Pos[1]), static_cast<double>(info.m_Pos[2]), haveBody ? "gelezen" : "afwezig",
                        haveBody ? static_cast<double>(mtx[3]) : 0.0, haveBody ? static_cast<double>(mtx[7]) : 0.0,
                        haveBody ? static_cast<double>(mtx[11]) : 0.0);
                }
            }
            if (state != 1)
                return false;
            auto& scan = *static_cast<EnemyScan*>(context);
            if (beast)
                scan.m_Beast = info.m_Actor; /* surveillee des l'apparition (ses premiers points faibles s'allument loin) */
            float pos[3] = {info.m_Pos[0], info.m_Pos[1], info.m_Pos[2]};
            if (haveBody && (beastWeakPoint || (std::fabs(mtx[3] - pos[0]) < 30.0f && std::fabs(mtx[7] - pos[1]) < 30.0f
                    && std::fabs(mtx[11] - pos[2]) < 30.0f))) {
                pos[0] = mtx[3];
                pos[1] = mtx[7];
                pos[2] = mtx[11];
            }
            for (float value : pos)
                if (!std::isfinite(value) || std::fabs(value) >= 10000.0f)
                    return false;
            const float dx = pos[0] - scan.m_Player[0], dy = pos[1] - scan.m_Player[1], dz = pos[2] - scan.m_Player[2];
            const float d2 = dx * dx + dy * dy + dz * dz;
            /* Le pilote doit aussi pouvoir s'approcher depuis le depart, les yeux encore fermes. */
            if (!beast && d2 > EnemyRadius * EnemyRadius)
                return false;
            EnemySeen seen;
            seen.m_Actor = info.m_Actor;
            seen.m_Key = info.m_HashId != 0 ? info.m_HashId : static_cast<std::uint32_t>(info.m_Actor);
            std::memcpy(seen.m_Pos, pos, sizeof(pos));
            seen.m_Dist2 = d2;
            std::uintptr_t lifePtr = 0;
            if (!coop::game::GetEnemyLife(info.m_Actor, seen.m_Life, seen.m_MaxLife, lifePtr))
                seen.m_Life = seen.m_MaxLife = -1;
            if (scan.m_Count < 16) {
                scan.m_Seen[scan.m_Count++] = seen;
            } else {
                /* Plein : remplace le plus eloigne s'il l'est davantage. */
                int far = 0;
                for (int i = 1; i < 16; ++i)
                    if (scan.m_Seen[i].m_Dist2 > scan.m_Seen[far].m_Dist2)
                        far = i;
                if (scan.m_Seen[far].m_Dist2 > d2)
                    scan.m_Seen[far] = seen;
            }
            return false;
        }

        void AppendEnemies(Line& line, const float player[3]) {
            static EnemyScan scan;
            scan = EnemyScan {};
            std::memcpy(scan.m_Player, player, sizeof(scan.m_Player));
            coop::game::ForEachListedActor(CollectEnemy, &scan);
            /* Bete du Fleau : Q,<masque natif des points faibles allumes>,<sequences On/Off vues>, puis K,<indice>,x,y,z
               (decimetres, monde) pour les points retenus par l'IA dans la visite courante.
               Ecrits avant les ennemis pour garder la place dans la ligne. */
            if (scan.m_Beast != 0) {
                coop::anim_state::Watch(coop::game::GetActorASList(scan.m_Beast));
                std::uint32_t events = 0;
                const auto animationMask = coop::anim_state::WeakMask(&events);
                coop::anim_state::BeastEyeMasks masks;
                const bool haveMask = coop::anim_state::ReadBeastWeakPoints(scan.m_Beast, masks);
                const auto bodyMask = masks.m_Active;
                /* Q conserve le bit 31 de ses premiers lecteurs pour le dernier oeil. */
                const auto wireMask = (bodyMask & 0x1ffffu) | ((bodyMask & (1u << 17)) << 14);
                static WeakScan weak;
                weak.m_Found = 0;
                coop::game::ForEachActorBody(scan.m_Beast, CollectWeakBody, &weak);
                static std::uint32_t s_LastMask = 0xffffffffu;
                const auto loggedMask = haveMask ? bodyMask : 0xffffffffu;
                static std::uint32_t s_LastAfterDamageA = 0xffffffffu, s_LastAfterDamageB = 0xffffffffu;
                if (loggedMask != s_LastMask || masks.m_AfterDamageA != s_LastAfterDamageA ||
                    masks.m_AfterDamageB != s_LastAfterDamageB) {
                    /* Diagnostic : drapeaux des corps quand le masque change (bit d'activite a identifier). */
                    s_LastMask = loggedMask;
                    s_LastAfterDamageA = masks.m_AfterDamageA;
                    s_LastAfterDamageB = masks.m_AfterDamageB;
                    char text[400];
                    int size = 0;
                    for (int i = 0; i < 19 && size < static_cast<int>(sizeof(text)) - 24; ++i)
                        if (weak.m_Found & (1u << i))
                            size += std::snprintf(text + size, sizeof(text) - size, " %d:%lx", i,
                                static_cast<unsigned long>(coop::game::GetBodyFlags(weak.m_Body[i])));
                    Logging.Log("[botw-coop] test : zwakke punten AI-masker %08x, reeksen %08x, DamageNN %08x/%08x, lichaam%s",
                        loggedMask, animationMask, masks.m_AfterDamageA, masks.m_AfterDamageB, size > 0 ? text : " aucun");
                }
                line.Append(" Q");
                line.Write(wireMask, ',', 16);
                line.Write(events, ',');
                /* Appels du jeu a getGanonBeastWeakPointIdxFromBody et dernier indice : une hausse apres un tir dit
                   qu'une fleche a atteint un corps de la Bete. */
                std::int32_t lastIndex = -1;
                line.Write(coop::anim_state::WeakIndexCalls(&lastIndex), ',');
                line.Write(lastIndex, ',');
                line.Write(masks.m_AfterDamageA, ',', 16);
                line.Write(masks.m_AfterDamageB, ',', 16);
                for (int i = 0; i < 19; ++i) {
                    if (!(bodyMask & weak.m_Found & (1u << i)) || sizeof(line.m_Text) - line.m_Size < 120)
                        continue;
                    line.Append(" K");
                    line.Write(i, ',');
                    for (float value : weak.m_Pos[i])
                        line.Write(static_cast<std::int64_t>(std::lround(value * 10.0f)), ',');
                    /* Bit 0x2 des drapeaux du corps : leve sur les points allumes (ganon16), a confirmer comme collision active. */
                    line.Write((coop::game::GetBodyFlags(weak.m_Body[i]) & 2) != 0 ? 1 : 0, ',');
                    /* Points allumes seulement (3 a la fois) : rotation du corps en centiemes, lignes de la matrice,
                       pour viser l'oeil de face (ganon17 : tirs alignes mais manques sous la plupart des angles). */
                    if ((weak.m_HasRot & (1u << i)) && sizeof(line.m_Text) - line.m_Size >= 160)
                        for (float value : weak.m_Rot[i])
                            line.Write(static_cast<std::int64_t>(std::lround(value * 100.0f)), ',');
                }
            }
            /* Du plus proche au plus eloigne, tant que la ligne a de la place. */
            for (int i = 0; i < scan.m_Count; ++i)
                for (int j = i + 1; j < scan.m_Count; ++j)
                    if (scan.m_Seen[j].m_Dist2 < scan.m_Seen[i].m_Dist2) {
                        const EnemySeen t = scan.m_Seen[i];
                        scan.m_Seen[i] = scan.m_Seen[j];
                        scan.m_Seen[j] = t;
                    }
            for (int i = 0; i < scan.m_Count; ++i) {
                if (sizeof(line.m_Text) - line.m_Size < 72)
                    break;
                const EnemySeen& e = scan.m_Seen[i];
                line.Append(" E");
                line.Write(e.m_Key, ',', 16);
                for (float value : e.m_Pos)
                    line.Float(value, ',');
                line.Write(e.m_Life, ',');
                line.Write(e.m_MaxLife, ',');
            }
            /* Sequence du creneau 0 de l'ennemi le plus robuste (le boss) : S,<cle>,<numero>,<nom>.
               Le pilote y lit le laser de Ganon (Attack_Eye_*) et sa chute (Down_*). */
            int boss = -1;
            for (int i = 0; i < scan.m_Count; ++i)
                if (scan.m_Seen[i].m_MaxLife >= 1000 && (boss < 0 || scan.m_Seen[i].m_MaxLife > scan.m_Seen[boss].m_MaxLife))
                    boss = i;
            if (scan.m_Beast == 0)
                coop::anim_state::Watch(boss >= 0 ? coop::game::GetActorASList(scan.m_Seen[boss].m_Actor) : 0);
            else
                for (int i = 0; i < scan.m_Count; ++i)
                    if (scan.m_Seen[i].m_Actor == scan.m_Beast)
                        boss = i; /* S : sequences du creneau 0 de la Bete */
            char seq[48];
            const auto count = coop::anim_state::Watched(seq, sizeof(seq));
            if (boss >= 0 && count != 0 && sizeof(line.m_Text) - line.m_Size > 80) {
                line.Append(" S");
                line.Write(scan.m_Seen[boss].m_Key, ',', 16);
                line.Write(count, ',');
                line.Put(',');
                line.Append(std::string_view(seq, std::strlen(seq)));
            }
        }

        constexpr std::uint32_t Crc32(const char* name) {
            std::uint32_t crc = 0xffffffff;
            for (; *name != '\0'; ++name) {
                crc ^= static_cast<unsigned char>(*name);
                for (int bit = 0; bit < 8; ++bit)
                    crc = (crc >> 1) ^ ((crc & 1) ? 0xedb88320u : 0u);
            }
            return ~crc;
        }

        int Flag(const std::uint32_t hash) {
            const int result = coop::flags::Query(hash);
            return result >= 0 ? (result & 1) : -1;
        }

        /*
         * Etat de Cryonis, 1.9.0 (analyse GPT Plus en lecture seule, accesseurs revérifiés dans le dump) :
         * RuneMgr = *(main+0x1e0cd40) ; visee = u8(+0x90) bit 0x10 (isRuneAiming, main+0xcc10d0) ;
         * rune choisie = s32(+0x248), 4 = Cryonis. IceMakerMgr = *(main+0x1e0cd10) ; marqueur de visee
         * u32(+0xfc) : 0 rien, 1 Freeze, 2 refuse, 3 sans cible, 4 cible brisable (tag IsRemainsWaterBullet) ;
         * recharge f32(+0x140) > 0 bloque Freeze et Shatter (main+0xb2d594). -1 : lecture impossible.
         */
        struct CryonisState {
            int m_RuneAiming = -1;
            int m_CryonisAiming = -1;
            int m_Marker = -1;
            int m_CanShatter = -1;
        };

        CryonisState ReadCryonis(const coop::game::PlayerState& player) {
            CryonisState out;
            if (player.m_PlayerActor == 0)
                return out;
            const auto base = exl::util::GetMainModuleInfo().m_Total.m_Start;
            std::uintptr_t rune = 0;
            std::uint8_t flags = 0;
            std::int32_t selected = -1;
            if (!Read(base + 0x1e0cd40, rune) || rune == 0 || !Read(rune + 0x90, flags) || !Read(rune + 0x248, selected))
                return out;
            out.m_RuneAiming = (flags & 0x10) != 0;
            out.m_CryonisAiming = out.m_RuneAiming && selected == 4;
            if (!out.m_CryonisAiming) {
                out.m_CanShatter = 0;
                return out;
            }
            std::uintptr_t ice = 0;
            std::uint32_t marker = 0;
            float cooldown = 0.0f;
            if (!Read(base + 0x1e0cd10, ice) || ice == 0 || !Read(ice + 0xfc, marker) || marker > 4)
                return out;
            out.m_Marker = static_cast<int>(marker);
            if (Read(ice + 0x140, cooldown) && std::isfinite(cooldown))
                out.m_CanShatter = marker == 4 && cooldown <= 0.0f;
            return out;
        }

        struct Press {
            std::uint64_t m_Sequence = 0;
            std::uint64_t m_Received = 0;
            std::uint64_t m_Down = 0;
            std::uint64_t m_Up = 0;
        };
        Press s_Press;
        bool s_ADown = false;
    }

    void CapturePad(std::uint64_t sequence, std::uint64_t received, bool commandedA, bool appliedA) {
        if (!g_Enabled.load(std::memory_order_relaxed) || appliedA == s_ADown)
            return;
        s_ADown = appliedA;
        if (appliedA) {
            if (commandedA)
                s_Press = {sequence, received, coop::clock::NowUs(), 0};
        } else if (s_Press.m_Sequence != 0 && s_Press.m_Up == 0) {
            s_Press.m_Up = coop::clock::NowUs();
        }
    }

    void OnFrame() {
        if (!g_Enabled.load(std::memory_order_relaxed) || !coop::game::IsSupported())
            return;
        /* Vie du joueur a chaque image : image et montant de la derniere perte (impact du laser de Ganon). */
        static int s_Life = -1;
        static std::uint32_t s_HitFrame = 0;
        static int s_HitAmount = 0;
        {
            int life = -1, maxLife = -1;
            std::uintptr_t ptr = 0;
            if (coop::game::IsWorldReady() && coop::game::GetPlayerLife(life, maxLife, ptr)) {
                if (s_Life > life) {
                    s_HitFrame = coop::anim_state::Frames();
                    s_HitAmount = s_Life - life;
                }
                s_Life = life;
            }
        }
        const auto now = coop::clock::NowUs();
        static std::uint64_t last = 0;
        if (now - last < 33000)
            return;
        last = now;
        const auto stage = coop::game::ReadLoadedStage();
        coop::game::PlayerState player;
        if (stage.m_Revision == 0 || !coop::game::ReadPlayer(player))
            return;
        const bool approach = std::strcmp(stage.m_Key, "MainField") == 0
            && player.m_Pos[0] >= 3450.0f && player.m_Pos[0] <= 3890.0f
            && player.m_Pos[2] >= -390.0f && player.m_Pos[2] <= 10.0f;
        /* Hors de Ruta : mode combat (ennemis proches, voir AppendEnemies). */
        constexpr std::uint32_t WeakFlags[] = {Crc32("Water_Relic_BreakWeakPoint1"), Crc32("Water_Relic_BreakWeakPoint2"),
            Crc32("Water_Relic_BreakWeakPoint3"), Crc32("Water_Relic_BreakWeakPoint4")};
        unsigned broken = 0;
        if (approach) {
            for (unsigned i = 0; i < 4; ++i)
                if (Flag(WeakFlags[i]) == 1)
                    broken |= 1u << i;
        }
        Camera camera;
        const bool validCamera = ReadCamera(camera);
        static Line line;
        line.m_Size = 0;
        line.m_Us = now;
        line.Append("RUTA");
        line.Write(now);
        line.Write(stage.m_Revision);
        line.Write(approach ? Flag(Crc32("Water_Relic_BattleTime")) : -1);
        line.Write(approach ? Flag(Crc32("Water_Relic_ChanceTime")) : -1);
        line.Write(broken);
        line.Write(static_cast<int>(coop::cutscene::IsEventActive()));
        for (float value : player.m_Pos)
            line.Float(value);
        line.Write(static_cast<int>(validCamera));
        line.Float(camera.m_Fovy);
        line.Float(camera.m_Aspect);
        for (float value : camera.m_View)
            line.Float(value);
        if (s_Press.m_Sequence != 0) {
            line.Append(" P");
            line.Write(s_Press.m_Sequence, ',');
            line.Write(s_Press.m_Received, ',');
            line.Write(s_Press.m_Down, ',');
            line.Write(s_Press.m_Up, ',');
        }
        const auto cryonis = ReadCryonis(player);
        line.Append(" C");
        line.Write(cryonis.m_RuneAiming, ',');
        line.Write(cryonis.m_CryonisAiming, ',');
        line.Write(cryonis.m_Marker, ',');
        line.Write(cryonis.m_CanShatter, ',');
        /* Horloge en images : F,<image>,<debut de la sequence surveillee>,<image et montant de la derniere
           perte de vie>,<vie en quarts>,<image du dernier A de parade chronometree>. */
        {
            char seq[4];
            std::uint32_t start = 0;
            coop::anim_state::Watched(seq, sizeof(seq), &start);
            line.Append(" F");
            line.Write(coop::anim_state::Frames(), ',');
            line.Write(start, ',');
            line.Write(s_HitFrame, ',');
            line.Write(s_HitAmount, ',');
            line.Write(s_Life, ',');
            line.Write(g_ParryFrame.load(std::memory_order_relaxed), ',');
        }
        if (approach)
            coop::game::ForEachListedActor(Collect, &line);
        else {
            MetalScan scan { &line, player.m_Pos };
            coop::game::ForEachListedActor(CollectMetal, &scan);
            AppendEnemies(line, player.m_Pos);
        }
        line.Put('\n');
        g_Latest.Store(line);
    }
}

#endif
