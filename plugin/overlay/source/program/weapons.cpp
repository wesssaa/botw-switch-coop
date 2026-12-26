#include "weapons.hpp"

#include "anim_state.hpp"
#include "champion_fx.hpp"
#include "clock.hpp"
#include "config.hpp"
#include "cutscene.hpp"
#include "flame_rules.hpp"
#include "game.hpp"
#include "notify.hpp"
#include "player_rows.hpp"
#include "players.hpp"
#include "warp_look.hpp"
#include "pops.hpp"
#include "sword_probe.hpp"
#include "session.hpp"

#include "lib.hpp"
#include <lib/log/logger_mgr.hpp>

#include <cmath>
#include <cstdio>
#include "net_probe.hpp"

using coop::config::Tr;

/* Meldingen worden bewust afgekapt (balk van max. 46 tekens). */
#pragma GCC diagnostic ignored "-Wformat-truncation"

namespace coop::weapons {

    namespace {

        /* out = inverse(a) * b, matrices rigides 3x4 (lignes) : b dans le repere de a. */
        void Relative(const float* a, const float* b, float* out) {
            const float t[3] = { b[3] - a[3], b[7] - a[7], b[11] - a[11] };
            for (int r = 0; r < 3; r++) {
                for (int c = 0; c < 3; c++)
                    out[r * 4 + c] = a[0 * 4 + r] * b[0 * 4 + c] + a[1 * 4 + r] * b[1 * 4 + c] + a[2 * 4 + r] * b[2 * 4 + c];
                out[r * 4 + 3] = a[0 * 4 + r] * t[0] + a[1 * 4 + r] * t[1] + a[2 * 4 + r] * t[2];
            }
        }

        /* out = a * b (b exprimee dans le repere de a -> monde). */
        void Compose(const float* a, const float* b, float* out) {
            for (int r = 0; r < 3; r++) {
                for (int c = 0; c < 3; c++)
                    out[r * 4 + c] = a[r * 4 + 0] * b[0 * 4 + c] + a[r * 4 + 1] * b[1 * 4 + c] + a[r * 4 + 2] * b[2 * 4 + c];
                out[r * 4 + 3] = a[r * 4 + 0] * b[3] + a[r * 4 + 1] * b[7] + a[r * 4 + 2] * b[11] + a[r * 4 + 3];
            }
        }

        std::uint32_t Crc32(const char* text) {
            std::uint32_t crc = 0xFFFFFFFFu;
            for (; *text != '\0'; text++) {
                crc ^= static_cast<std::uint8_t>(*text);
                for (int k = 0; k < 8; k++)
                    crc = (crc >> 1) ^ (0xEDB88320u & (0u - (crc & 1u)));
            }
            return ~crc;
        }

        /* ---- Joueur local ---- */

        constexpr int ScanEvery = 3;         /* 10 releves par seconde a 30 images/s */
        constexpr float MaxFlat = 0.9f;      /* objet porte : a moins de 0,9 m de l'axe de Link... */
        constexpr float MinHeight = 0.30f;   /* ... et a plus de 30 cm au-dessus de ses pieds (un objet au sol est ignore) */
        constexpr float MaxHeight = 2.2f;
        constexpr int MaxNear = 16;

        std::uint64_t s_LocalFrames = 0;
        Pose s_Sent[Slots];
        char s_SentNames[Slots][48];
        std::uintptr_t s_SlotActor[Slots] = {};
        std::uint32_t s_FastSeen = 0;
        std::uint64_t s_FastUntil = 0;
        int s_FewerScans = 0;
        int s_LocalLogs = 0;
        int s_FireLogs = 0;

        constexpr const char* SlateActor = "Item_Conductor";
        /* Ruim : bij het op- en afstappen hangt Link zelf tot 1,9 m naast en 1,3 m onder zijn plek (die is dan al die van het zadel).
           Met de grenzen van een wapen verdween de Slate bij elke keer opstappen (sessie 22-12-2026). Hij is er maar een keer. */
        constexpr float SlateReach = 2.4f, SlateMin = -2.0f, SlateMax = 3.2f;

        /* Pijl op de gespannen boog : een gewone pijlacteur die Link vasthoudt zolang hij richt. */
        constexpr const char* ArrowActors[] = { "NormalArrow", "FireArrow", "IceArrow", "ElectricArrow", "BombArrow_A", "AncientArrow",
                                                "BrightArrow", "BrightArrowTP" };
        constexpr float ArrowReach = 1.4f;

        bool IsArrowName(const char* name) {
            const std::size_t n = std::strlen(name);
            if (n < 8 || std::strstr(name, "Arrow") == nullptr)
                return false;
            for (const char* arrow : ArrowActors)
                if (std::strcmp(arrow, name) == 0)
                    return true;
            return false;
        }

        bool Aiming() {
            const std::uint8_t shown = coop::anim_state::Shown();
            if (shown == coop::anim_state::Aim || shown == coop::anim_state::SneakAim)
                return true;
            /* Te paard toont Shown() de rijstand : dan telt het begin van het spannen, tot de volgende actie (het schot). */
            return coop::anim_state::g_LocalAction.load(std::memory_order_relaxed) == coop::anim_state::ActBowCharge;
        }

        struct NearCtx {
            float m_Pos[3];
            std::uintptr_t m_Actors[MaxNear];
            int m_Count;
            std::uintptr_t m_Items[MaxNear];  /* materiaux (Item_*) a moins de 3 m */
            std::uintptr_t m_Slate;
            float m_Draw[3];                  /* Links trekhand (of Link zelf) : daar zit de pijl die telt */
            std::uintptr_t m_Arrow;
            float m_ArrowDist;
            int m_ItemCount;
        };

        /*
         * Materiaux tenus : d'apres botw-coop (reverse-engineering.md, inventaire), « Tenir » dans le
         * menu fait apparaitre l'objet dans les mains de Link (~1,1 m au-dessus de ses pieds) a la
         * fermeture du menu ; A le pose. Un Item_* tenu (meme zone que les objets portes) qui quitte
         * les mains est surveille comme une arme lachee. A reverifier en jeu (essai mt1).
         */
        constexpr int MaxHeld = 6;
        std::uintptr_t s_PrevHeld[MaxHeld] = {};
        char s_PrevHeldName[MaxHeld][48] = {};
        int s_PrevHeldCount = 0;

        /*
         * Seuls les Item_* que l'inventaire a deja contenus (materiaux, plats) comptent : un autre
         * acteur Item_* reste pres de Link sans etre un objet tenu (Item_Conductor, vu a 0,84 m, essai
         * mt1). Noms releves dans l'inventaire toutes les 3 s ; la liste ne fait que grandir.
         */
        constexpr int MatMax = 160;
        constexpr std::uint32_t MatTypes = (1u << 7) | (1u << 8);
        coop::game::PouchEntry s_MatRead[MatMax];
        char s_MatNames[MatMax][48] = {};
        int s_MatCount = 0;
        int s_MatScans = 0;

        void RefreshMaterialNames() {
            if (s_MatScans++ % 30 != 0)
                return;
            const int n = coop::game::ReadPouch(s_MatRead, MatMax, MatTypes);
            for (int i = 0; i < n; i++) {
                bool known = false;
                for (int k = 0; k < s_MatCount && !known; k++)
                    known = std::strcmp(s_MatNames[k], s_MatRead[i].m_Name) == 0;
                if (!known && s_MatCount < MatMax)
                    std::memcpy(s_MatNames[s_MatCount++], s_MatRead[i].m_Name, sizeof(s_MatNames[0]));
            }
        }

        /* Journal des quantites de fleches (type 2 de l'inventaire), relues toutes les ~1 s : preuve des collectes
           individuelles (fleches electriques de Vah Ruta) et de leur conservation apres rechargement. Lecture seule. */
        constexpr int ArrowKinds = 8;
        coop::game::PouchEntry s_ArrowRead[ArrowKinds];
        char s_ArrowNames[ArrowKinds][48] = {};
        int s_ArrowCounts[ArrowKinds] = {};
        int s_ArrowKnown = -1; /* -1 : premier releve pas encore fait */
        int s_ArrowScans = 0;
        std::uintptr_t s_ArrowPlayer = 0;

        void LogArrowCounts(std::uintptr_t player) {
            if (s_ArrowScans++ % 10 != 0)
                return;
            const int n = coop::game::ReadPouch(s_ArrowRead, ArrowKinds, 1u << 2);
            if (n < 0)
                return;
            const bool first = s_ArrowKnown < 0 || player != s_ArrowPlayer;
            s_ArrowPlayer = player;
            for (int i = 0; i < n; i++) {
                int k = 0;
                while (k < s_ArrowKnown && std::strcmp(s_ArrowNames[k], s_ArrowRead[i].m_Name) != 0)
                    k++;
                const int before = k < s_ArrowKnown ? s_ArrowCounts[k] : 0;
                if (first || before != s_ArrowRead[i].m_Value)
                    Logging.Log("[botw-coop] pijlen : %s %d -> %d%s", s_ArrowRead[i].m_Name, before, s_ArrowRead[i].m_Value,
                        first ? " (eerste meting)" : "");
            }
            for (int k = 0; k < s_ArrowKnown; k++) {
                bool still = false;
                for (int i = 0; i < n && !still; i++)
                    still = std::strcmp(s_ArrowNames[k], s_ArrowRead[i].m_Name) == 0;
                if (!still && !first)
                    Logging.Log("[botw-coop] pijlen : %s %d -> 0", s_ArrowNames[k], s_ArrowCounts[k]);
            }
            s_ArrowKnown = n;
            for (int i = 0; i < n; i++) {
                std::memcpy(s_ArrowNames[i], s_ArrowRead[i].m_Name, sizeof(s_ArrowNames[0]));
                s_ArrowCounts[i] = s_ArrowRead[i].m_Value;
            }
        }

        bool IsPouchMaterial(const char* name) {
            for (int k = 0; k < s_MatCount; k++)
                if (std::strcmp(s_MatNames[k], name) == 0)
                    return true;
            return false;
        }

        /* ---- Dons ---- */

        constexpr int LetGoScans = 100;    /* surveillee 10 s apres avoir quitte Link */

        struct Held {
            std::uintptr_t m_Actor = 0;
            char m_Name[48] = {};
        };
        Held s_PrevWorn[Slots];
        int s_PrevWornCount = 0;

        constexpr int StillScans = 10;     /* immobile 1 s (une arme maniee bouge) */

        struct LetGo {
            std::uintptr_t m_Actor = 0;
            char m_Name[48] = {};
            int m_Scans = 0;
            float m_Pos[3] = {};
            int m_Still = 0;
            coop::game::WeaponBonus m_Bonus;
            bool m_FromPouch = false;   /* sortie de l'inventaire constatee (arme) */
            bool m_Quiet = false;       /* buit : geen melding op het scherm */
        };
        LetGo s_LetGo[24]; /* ook de buit van een groepje vijanden (NoteKill) */
        int s_GiftLogs = 0;

        /*
         * Bonus des armes : l'acteur lache ne dit pas ou il le garde (botw-coop non plus,
         * reverse-engineering.md « Weapon bonuses »). On relit donc les armes de l'inventaire ~3 fois
         * par seconde ; une arme qui en sort est notee (nom, bonus) pendant 15 s. Quand une arme
         * quitte Link, la derniere notee sous ce nom donne son bonus. (L'objet sort de l'inventaire des
         * le choix « Lacher », menu encore ouvert, avant que l'acteur ne quitte Link.)
         */
        constexpr int PouchMax = 64;
        constexpr std::uint32_t WeaponTypes = (1u << 0) | (1u << 1) | (1u << 3); /* epee, arc, bouclier */
        constexpr int PouchEvery = 3;          /* releves : ~3 fois par seconde */
        constexpr int RemovedKeepScans = 150;  /* 15 s */
        coop::game::PouchEntry s_PouchPrev[PouchMax];
        coop::game::PouchEntry s_PouchNow[PouchMax];
        int s_PouchPrevN = -1;
        int s_PouchScans = 0;

        struct Removed {
            char m_Name[48] = {};
            coop::game::WeaponBonus m_Bonus;
            int m_Scan = -1000000;
            bool m_Used = true;
        };
        Removed s_Removed[8];
        int s_RemovedNext = 0;

        bool SameEntry(const coop::game::PouchEntry& a, const coop::game::PouchEntry& b) {
            return std::strcmp(a.m_Name, b.m_Name) == 0 && a.m_Bonus.m_Flags == b.m_Bonus.m_Flags && a.m_Bonus.m_Value == b.m_Bonus.m_Value;
        }

        /* Relit l'inventaire ; note les armes qui en sont sorties depuis la lecture precedente. */
        void RefreshPouch(bool force) {
            if (++s_PouchScans % PouchEvery != 0 && !force)
                return;
            const int now = coop::game::ReadPouch(s_PouchNow, PouchMax, WeaponTypes);
            if (now < 0)
                return;
            if (s_PouchPrevN < 0)
                Logging.Log("[botw-coop] giften : inventaris gelezen, %d wapen(s)", now);
            for (int i = 0; s_PouchPrevN > 0 && i < s_PouchPrevN; i++) {
                /* Combien de copies identiques (nom + bonus) avant / maintenant ; on ne note qu'a la derniere. */
                int before = 0, after = 0, later = 0;
                for (int j = 0; j < s_PouchPrevN; j++) {
                    before += SameEntry(s_PouchPrev[j], s_PouchPrev[i]);
                    later += j > i && SameEntry(s_PouchPrev[j], s_PouchPrev[i]);
                }
                for (int j = 0; j < now; j++)
                    after += SameEntry(s_PouchNow[j], s_PouchPrev[i]);
                if (later < before - after) {
                    Removed& r = s_Removed[s_RemovedNext++ % 8];
                    std::memcpy(r.m_Name, s_PouchPrev[i].m_Name, sizeof(r.m_Name));
                    r.m_Bonus = s_PouchPrev[i].m_Bonus;
                    r.m_Scan = s_PouchScans;
                    r.m_Used = false;
                    if (s_GiftLogs++ < 20)
                        Logging.Log("[botw-coop] giften : %s uit de inventaris gehaald (bonus %x/%d)", r.m_Name, r.m_Bonus.m_Flags, r.m_Bonus.m_Value);
                }
            }
            std::memcpy(s_PouchPrev, s_PouchNow, sizeof(s_PouchPrev[0]) * static_cast<std::size_t>(now));
            s_PouchPrevN = now;
        }

        /* Prend la sortie d'inventaire la plus recente de l'arme `name` (15 dernieres secondes, pas
           encore servie) : true et son bonus si elle existe. */
        bool TakeRemoved(const char* name, coop::game::WeaponBonus& bonus) {
            RefreshPouch(true);
            Removed* best = nullptr;
            for (Removed& r : s_Removed)
                if (!r.m_Used && s_PouchScans - r.m_Scan <= RemovedKeepScans && std::strcmp(r.m_Name, name) == 0
                    && (best == nullptr || r.m_Scan > best->m_Scan))
                    best = &r;
            if (best == nullptr)
                return false;
            best->m_Used = true;
            bonus = best->m_Bonus;
            return true;
        }

        /* Une arme de ce nom est sortie de l'inventaire dans les 15 dernieres secondes et n'a pas encore servi. */
        bool RecentlyRemoved(const char* name) {
            for (const Removed& r : s_Removed)
                if (!r.m_Used && s_PouchScans - r.m_Scan <= RemovedKeepScans && std::strcmp(r.m_Name, name) == 0)
                    return true;
            return false;
        }

        bool IsWornRel(const float* rel) {
            const float x = rel[3], y = rel[7], z = rel[11];
            return y >= 0.30f && y <= 2.2f && x * x + z * z <= 0.9f * 0.9f;
        }

        /* ---- Objets au sol partages (NOTES 5.95) ----
         * Un objet lache par un joueur (arme, bouclier, arc, materiau pose) qui s'immobilise au sol est
         * annonce (GDRP) : le partenaire cree le meme acteur au meme endroit, avec la meme durabilite.
         * Les deux copies sont suivies ; celle qui disparait pres de son joueur (ramassee) est annoncee
         * (GPCK) et l'autre est retiree. Le bonus d'une arme n'est pas porte par l'acteur (voir plus
         * haut) : la copie du partenaire n'en a pas. */
        constexpr int MaxDrops = 48;
        constexpr float DropShareRange = 120.0f;  /* partenaire a moins de 120 m : sa zone est chargee */
        constexpr float DropForgetRange = 220.0f; /* partner verder weg : zijn kopie is ontladen, bij terugkomst opnieuw melden */
        constexpr float DropLoadRange = 150.0f;   /* a la reception : on ne cree que pres de soi */
        constexpr float PickRange = 3.5f;         /* disparu a moins de 3,5 m du joueur : ramasse */
        constexpr int DropWaitScans = 100;        /* creation attendue 10 s au plus */
        constexpr int MaxBefore = 8;

        constexpr std::uint64_t MoreSettledMs = 2000;

        struct Drop {
            std::uintptr_t m_Actor = 0;
            int m_Owner = 0;               /* joueur qui l'a lache */
            std::uint32_t m_Id = 0;        /* numero donne par ce joueur */
            char m_Name[48] = {};
            float m_Pos[3] = {};
            bool m_Pending = false;        /* copie demandee au jeu, pas encore trouvee */
            bool m_Cancelled = false;      /* ramassee chez l'autre avant d'exister ici */
            bool m_Dying = false;          /* destruction demandee : reste exclue tant qu'elle est listee (relecture Codex) */
            int m_Wait = 0;
            int m_Value = 0;
            int m_InPouch = -1;            /* exemplaires de ce nom dans l'inventaire au releve precedent, -1 inconnu */
            bool m_Recount = false;        /* NoteBaseline mag weer omhoog */
            std::uint64_t m_MoreSince = 0; /* sinds wanneer er meer in de tas zit zonder venster of filmpje, 0 = niet */
            int m_GoneScans = 0;           /* releves depuis sa disparition pres de nous, inventaire pas encore change */
            std::uintptr_t m_Before[MaxBefore] = {};  /* acteurs du meme nom deja la avant la demande */
            int m_BeforeN = 0;
            coop::game::WeaponBonus m_Bonus;  /* bonus de l'arme lachee, pose sur l'objet quand on ramasse la copie */
            std::uintptr_t m_Known[32] = {};  /* armes de ce nom dans l'inventaire avant le ramassage (copie d'arme) */
            int m_KnownN = -1;
            int m_PatchTries = 0;
            std::uintptr_t m_PickedItem = 0;  /* arme : objet de l'inventaire arrive au ramassage de la copie */
            bool m_Quiet = false;             /* buit of opnieuw gemeld : geen melding op het scherm */
            std::uint64_t m_ToldTrack = 0;    /* van ons : bezoek van de partner waarin hij het al hoorde, 0 = nog niet */
            int m_Told[coop::players::Max] = {};  /* van ons, met drie of vier spelers : wie het al hoorde */
            bool m_PeerPicked = false;        /* l'autre a annonce le ramassage alors que notre copie venait de
                                                 disparaitre sans etre encore comptee : doublon a regler si elle arrive */
        };

        bool IsWeaponCopy(const Drop& d) {
            return d.m_Owner != coop::session::g_LocalId && std::strncmp(d.m_Name, "Weapon_", 7) == 0;
        }
        Drop s_Drops[MaxDrops];
        std::uint32_t s_NextDropId = 1;

        /* Copie d'un objet lache par le partenaire (deja trouvee, ou encore attendue : acteur de ce nom absent
           avant la demande). Jamais prise pour un objet porte par Link : essai gd14, la copie de la hache creee
           a 0,7 m de J2 a ete vue « portee » un releve, annoncee au partenaire puis surveillee comme un don. */
        bool IsPartnerDropCopy(std::uintptr_t actor, const char* name) {
            for (const Drop& d : s_Drops) {
                if (d.m_Owner == coop::session::g_LocalId)
                    continue;
                if (d.m_Actor != 0 && d.m_Actor == actor)
                    return true;
                if (d.m_Pending && name != nullptr && std::strcmp(d.m_Name, name) == 0) {
                    /* Seulement pres du point de creation, comme CollectSameName (relecture Codex : m_Before ne
                       recense que les acteurs a moins de 4 m ; une arme du meme nom portee ailleurs etait exclue). */
                    float p[3];
                    coop::game::GetActorPos(actor, p);
                    const float dx = p[0] - d.m_Pos[0], dy = p[1] - d.m_Pos[1], dz = p[2] - d.m_Pos[2];
                    if (dx * dx + dy * dy + dz * dz > 4.0f * 4.0f)
                        continue;
                    bool before = false;
                    for (int i = 0; i < d.m_BeforeN && i < MaxBefore; i++)
                        before |= d.m_Before[i] == actor;
                    if (!before)
                        return true;
                }
            }
            return false;
        }

        /* Objets partages ramasses ici dans les 5 dernieres secondes : un GPCK de l'autre pour l'un d'eux
           veut dire qu'il a ete ramasse des deux cotes (doublon, journalise). */
        struct Picked {
            int m_Owner = 0;
            std::uint32_t m_Id = 0;
            std::uint64_t m_Scan = 0;
            char m_Name[48] = {};  /* GPCK ne porte pas le nom (relecture Gemini : journal sans nom) */
            std::uintptr_t m_Item = 0;  /* arme : l'objet arrive dans l'inventaire (copie ramassee) */
            bool m_Done = false;        /* doublon deja regle */
        };
        Picked s_Picked[8];
        std::uint32_t s_PickedNext = 0;
        std::uint64_t s_DropScans = 0;
        int s_DropLogs = 0;

        /* Inventaire relu pour confirmer un ramassage (relecture Codex : la seule proximite donnait de faux
           ramassages, objet pose sur une pente a cote de Link). Arme, arc, bouclier : un exemplaire par
           entree ; fleches, materiaux, plats : le nombre de la pile. */
        constexpr int DropPouchMax = 420;  /* l'inventaire entier (420 entrees au plus, relecture Codex) */
        coop::game::PouchEntry s_DropPouch[DropPouchMax];

        int CountInPouch(const char* name, int n) {
            int count = 0;
            for (int i = 0; i < n; i++)
                if (std::strcmp(s_DropPouch[i].m_Name, name) == 0) {
                    const int type = s_DropPouch[i].m_Type;
                    count += (type == 0 || type == 1 || type == 3) ? 1 : s_DropPouch[i].m_Value;
                }
            return count;
        }

        /* Destruction demandee : l'entree garde l'acteur (exclu des recherches) jusqu'a sa disparition. */
        void MarkDying(Drop& d) {
            const std::uintptr_t actor = d.m_Actor;
            d = Drop {};
            d.m_Actor = actor;
            d.m_Dying = true;
        }

        bool DropTracked(std::uintptr_t actor) {
            for (const Drop& d : s_Drops)
                if (actor != 0 && d.m_Actor == actor)
                    return true;
            return false;
        }

        struct SameNameCtx {
            const char* m_Name;
            float m_Pos[3];
            const Drop* m_Skip;   /* demande en cours : ignore ses m_Before et les copies deja suivies */
            std::uintptr_t m_Found[MaxBefore];
            int m_Count;
        };

        bool CollectSameName(const coop::game::ActorInfo& info, void* user) {
            auto& ctx = *static_cast<SameNameCtx*>(user);
            if (std::strcmp(info.m_Name, ctx.m_Name) != 0)
                return false;
            const float dx = info.m_Pos[0] - ctx.m_Pos[0], dy = info.m_Pos[1] - ctx.m_Pos[1], dz = info.m_Pos[2] - ctx.m_Pos[2];
            if (dx * dx + dy * dy + dz * dz > 4.0f * 4.0f)
                return false;
            if (ctx.m_Skip != nullptr) {
                for (int k = 0; k < ctx.m_Skip->m_BeforeN; k++)
                    if (ctx.m_Skip->m_Before[k] == info.m_Actor)
                        return false;
                if (DropTracked(info.m_Actor))
                    return false;
            }
            if (ctx.m_Count < MaxBefore)
                ctx.m_Found[ctx.m_Count++] = info.m_Actor;
            return ctx.m_Count >= MaxBefore;
        }

        Drop* FreeDrop() {
            for (Drop& d : s_Drops)
                if (d.m_Actor == 0 && !d.m_Pending)
                    return &d;
            return nullptr;
        }

        bool IsPuppetCopy(std::uintptr_t actor);

        struct AliveNearCtx {
            float m_Pos[3];
            bool  m_Found;
        };
        bool AliveNear(const coop::game::ActorInfo& info, void* user) {
            auto& ctx = *static_cast<AliveNearCtx*>(user);
            if (info.m_Name == nullptr || std::strncmp(info.m_Name, "Enemy_", 6) != 0)
                return false;
            const float dx = info.m_Pos[0] - ctx.m_Pos[0], dy = info.m_Pos[1] - ctx.m_Pos[1], dz = info.m_Pos[2] - ctx.m_Pos[2];
            int life = 0, most = 0;
            std::uintptr_t at = 0;
            ctx.m_Found = dx * dx + dy * dy + dz * dz < 3.5f * 3.5f && coop::game::GetEnemyLife(info.m_Actor, life, most, at) && life > 0;
            return ctx.m_Found;
        }
        /* Kan een levende vijand dit wapen vasthouden ? Dan is het geen buit. */
        bool HeldByEnemy(const float pos[3]) {
            AliveNearCtx ctx { { pos[0], pos[1], pos[2] }, false };
            coop::game::ForEachListedActor(AliveNear, &ctx);
            return ctx.m_Found;
        }

        /* Copie d'un objet lache par le partenaire : creee pres de nous seulement. */
        void ReceiveDrop(const Gift& g) {
            coop::game::PlayerState st;
            if (!coop::game::ReadPlayer(st))
                return;
            const float dx = g.m_Pos[0] - st.m_Pos[0], dy = g.m_Pos[1] - st.m_Pos[1], dz = g.m_Pos[2] - st.m_Pos[2];
            const float dist = std::sqrt(dx * dx + dy * dy + dz * dz);
            if (dist > DropLoadRange) {
                if (s_DropLogs++ < 40)
                    Logging.Log("[botw-coop] object op de grond : %s laten vallen door speler %d op %.0f m van ons, geen kopie", g.m_Name, g.m_From,
                        static_cast<double>(dist));
                return;
            }
            /* Al bekend, of net hier opgeraapt : een herhaling maakt nooit een tweede. */
            for (const Drop& known : s_Drops)
                if ((known.m_Actor != 0 || known.m_Pending) && known.m_Owner == g.m_Owner && known.m_Id == g.m_DropId)
                    return;
            for (const Picked& p : s_Picked)
                if (p.m_Scan != 0 && p.m_Owner == g.m_Owner && p.m_Id == g.m_DropId)
                    return;
            Drop* d = FreeDrop();
            if (d == nullptr)
                return;
            *d = Drop {};
            d->m_Quiet = g.m_Quiet;
            d->m_Owner = g.m_Owner;
            d->m_Id = g.m_DropId;
            std::memcpy(d->m_Name, g.m_Name, sizeof(d->m_Name));
            d->m_Name[sizeof(d->m_Name) - 1] = '\0';
            std::memcpy(d->m_Pos, g.m_Pos, sizeof(d->m_Pos));
            d->m_Value = g.m_Value;
            if (std::strncmp(g.m_Name, "Weapon_", 7) == 0)
                d->m_Bonus = coop::game::WeaponBonus { g.m_BonusFlags, g.m_BonusValue };
            SameNameCtx ctx { d->m_Name, { g.m_Pos[0], g.m_Pos[1], g.m_Pos[2] }, nullptr, {}, 0 };
            coop::game::ForEachListedActor(CollectSameName, &ctx);
            std::memcpy(d->m_Before, ctx.m_Found, sizeof(d->m_Before));
            d->m_BeforeN = ctx.m_Count;
            /* Wapen van een vijand dat hier zelf ook al op de grond viel : dat is de kopie, geen tweede erbij. */
            if (g.m_Quiet && std::strncmp(g.m_Name, "Weapon_", 7) == 0)
                for (int i = 0; i < ctx.m_Count; i++) {
                    float at[3];
                    coop::game::GetActorPos(ctx.m_Found[i], at);
                    if (DropTracked(ctx.m_Found[i]) || IsPuppetCopy(ctx.m_Found[i]) || HeldByEnemy(at))
                        continue;
                    d->m_Actor = ctx.m_Found[i];
                    coop::game::SetActorLifeValue(d->m_Actor, d->m_Value);
                    Logging.Log("[botw-coop] object op de grond : %s (nr.%x van speler %d) lag hier al, geen tweede", d->m_Name, d->m_Id, g.m_From);
                    return;
                }
            /* 30 cm plus haut : l'objet retombe sur le sol au lieu d'y etre enfonce. */
            const float at[3] = { g.m_Pos[0], g.m_Pos[1] + 0.3f, g.m_Pos[2] };
            d->m_Pending = coop::game::RequestCreateActorAwake(d->m_Name, at);
            Logging.Log("[botw-coop] object op de grond : %s (waarde %d, bonus %x/%d) laten vallen door speler %d op (%.1f, %.1f, %.1f), op %.1f m van ons : kopie %s",
                d->m_Name, d->m_Value, d->m_Bonus.m_Flags, d->m_Bonus.m_Value, g.m_From, static_cast<double>(g.m_Pos[0]), static_cast<double>(g.m_Pos[1]),
                static_cast<double>(g.m_Pos[2]), static_cast<double>(dist), d->m_Pending ? "gevraagd" : "GEWEIGERD");
            if (!d->m_Pending)
                *d = Drop {};
            else if (!g.m_Quiet && dist < 40.0f && std::strcmp(g.m_Name, "Obj_FireWoodBundle") != 0) { /* bundel : uit een stam, niemand liet hem vallen */
                char msg[160];
                std::snprintf(msg, sizeof(msg), Tr("%s liet vallen: %s", "%s dropped: %s"), coop::net_probe::Name(g.m_From).c, coop::notify::ItemName(g.m_Name));
                coop::notify::Post(msg, coop::notify::TagExtra);
            }
        }

        int PouchNow(int& n);

        /*
         * Ramasse des deux cotes en meme temps (les deux annonces se sont croisees). Regle : celui qui a lache
         * l'objet le garde ; l'autre retire la copie qu'il vient de ramasser de son inventaire
         * (PauseMenuDataMgr::removeItem ; pour une arme, l'objet precis arrive au ramassage). Fil du jeu.
         */
        void ResolveDuplicate(const char* name, std::uintptr_t item, int owner, int from) {
            if (owner == coop::session::g_LocalId) {
                Logging.Log("[botw-coop] object op de grond : %s ook opgepakt door speler %d op hetzelfde moment : DUBBEL, wij houden het "
                    "(wij hadden het laten vallen), de ander haalt het zijne weg", name, from);
                return;
            }
            const bool weapon = std::strncmp(name, "Weapon_", 7) == 0;
            int before = -1, after = -1;
            std::uintptr_t removed = 0;
            /* Arme sans objet precis (introuvable) : on retire quand meme une arme de ce nom (relecture Gemini). */
            const bool ok = coop::game::RemoveInventoryItem(name, weapon ? item : 0, before, after, &removed);
            /* L'echange de valeurs a deplace l'identite de `removed` vers `item` : les autres doublons en attente
               qui visaient `removed` visent maintenant `item` (relecture Codex). */
            if (ok && removed != 0 && removed != item)
                for (Picked& p : s_Picked)
                    if (p.m_Item == removed)
                        p.m_Item = item;
            Logging.Log("[botw-coop] object op de grond : %s ook opgepakt door speler %d (die het had laten vallen) op hetzelfde moment : DUBBEL, "
                "ons exemplaar %s%s (objecten %d -> %d)", name, from, ok ? "uit de tas gehaald" : "NIET WEGGEHAALD (niet gevonden)",
                weapon && item == 0 ? " (exact wapen onbekend : een met deze naam)" : "", before, after);
            char msg[160];
            std::snprintf(msg, sizeof(msg), Tr("%s houdt: %s", "%s keeps: %s"), coop::net_probe::Name(from).c, coop::notify::ItemName(name));
            coop::notify::Post(msg);
        }

        /* Wij en speler from raapten tegelijk op wat owner liet vallen. Raapte owner het zelf ook op, dan houdt hij het. Van twee
           anderen (kan pas met drie spelers) houdt het laagste nummer het : allebei weghalen liet het voorwerp verdwijnen. */
        bool WeKeep(int owner, int from) {
            return owner != coop::session::g_LocalId && owner != from && coop::session::g_LocalId < from;
        }

        /* Le partenaire a ramasse un objet partage : notre copie est retiree. */
        void ReceivePick(const Gift& g) {
            for (Picked& p : s_Picked)
                if (!p.m_Done && p.m_Owner == g.m_Owner && p.m_Id == g.m_DropId && p.m_Scan != 0 && s_DropScans - p.m_Scan <= 50
                    && g.m_Reason != 1) {
                    if (WeKeep(g.m_Owner, g.m_From)) { /* niet klaar : de eigenaar kan het ook nog melden */
                        Logging.Log("[botw-coop] object op de grond : %s ook opgepakt door speler %d, wij houden het (laagste nummer)", p.m_Name, g.m_From);
                        continue;
                    }
                    p.m_Done = true;
                    ResolveDuplicate(p.m_Name, p.m_Item, p.m_Owner, g.m_From);
                }
            for (Drop& d : s_Drops) {
                if ((d.m_Actor == 0 && !d.m_Pending) || d.m_Owner != g.m_Owner || d.m_Id != g.m_DropId)
                    continue;
                if (d.m_Pending) {
                    d.m_Cancelled = true;
                    Logging.Log("[botw-coop] object op de grond : %s opgepakt door speler %d voordat onze kopie bestond", d.m_Name, g.m_From);
                    return;
                }
                const bool alive = coop::game::IsActorListed(d.m_Actor) && coop::game::GetActorState(d.m_Actor) != 3
                    && std::strcmp(coop::game::GetActorName(d.m_Actor), d.m_Name) == 0;
                /* Notre copie a deja disparu et l'inventaire l'a gagnee, mais notre annonce n'est pas encore
                   partie : ramassee des deux cotes en meme temps. */
                if (!alive && g.m_Reason != 1 && d.m_Owner != coop::session::g_LocalId && d.m_InPouch >= 0) {
                    if (WeKeep(d.m_Owner, g.m_From))
                        return; /* zit het straks in onze tas, dan melden wij het gewoon en haalt hij het zijne weg */
                    int pouchN = -1;
                    if (CountInPouch(d.m_Name, PouchNow(pouchN)) > d.m_InPouch) {
                        const std::uintptr_t item = IsWeaponCopy(d) && d.m_KnownN >= 0
                            ? coop::game::FindNewPouchWeapon(d.m_Name, d.m_Known, d.m_KnownN) : 0;
                        ResolveDuplicate(d.m_Name, item, d.m_Owner, g.m_From);
                        d = Drop {};
                        return;
                    }
                    /* Disparue mais pas encore comptee (l'inventaire peut la montrer jusqu'a 1 s plus tard) : on
                       garde l'entree ; si elle arrive, doublon a regler, sinon on l'oublie (relecture Gemini). */
                    d.m_PeerPicked = true;
                    Logging.Log("[botw-coop] object op de grond : %s opgepakt door speler %d terwijl onze kopie verdween : we wachten op "
                        "de inventaris", d.m_Name, g.m_From);
                    return;
                }
                const bool deleted = alive && coop::game::DeleteActor(d.m_Actor);
                Logging.Log("[botw-coop] object op de grond : %s %s door speler %d -> onze kopie %s", d.m_Name,
                    g.m_Reason == 1 ? "vernietigd (bij hem verdwenen zonder in zijn tas te komen)" : "opgepakt", g.m_From,
                    deleted ? "weggehaald" : (alive ? "NIET WEGGEHAALD" : "al weg"));
                if (g.m_Reason != 1 && !d.m_Quiet) {
                    char msg[160];
                    std::snprintf(msg, sizeof(msg), Tr("%s pakte op: %s", "%s picked up: %s"), coop::net_probe::Name(g.m_From).c, coop::notify::ItemName(d.m_Name));
                    coop::notify::Post(msg, coop::notify::TagExtra);
                }
                if (deleted)
                    MarkDying(d);
                else
                    d = Drop {};
                return;
            }
        }

        /* Suivi des objets partages (les notres et les copies), 10 fois par seconde. */
        /* Inventaire lu au plus une fois par releve, seulement si un objet partage est a portee. */
        int PouchNow(int& n) {
            if (n < 0)
                n = coop::game::ReadPouch(s_DropPouch, DropPouchMax);
            return n < 0 ? 0 : n;
        }

        /* Releve de reference avant un eventuel ramassage : nombre d'exemplaires et, pour la copie d'une arme,
           les objets deja dans l'inventaire (pour retrouver ensuite celui qui arrive). */
        void NoteBaseline(Drop& d, int& pouchN) {
            /* Niet omhoog zolang hij hier ligt : bij de eerste keer oprapen houdt het venster van het spel hem nog in de lijst
               terwijl hij al in de tas zit. Dan leek hij daarna "vernietigd". (Zelfde vondst in botw-coop, commit baa5748.) */
            const int count = CountInPouch(d.m_Name, PouchNow(pouchN));
            if (d.m_InPouch >= 0 && count > d.m_InPouch && !d.m_Recount) {
                /* Blijft het er een zonder venster en ligt de kopie er na 2 s nog, dan was het een ander exemplaar dat we
                   oppakten. Anders kreeg dat later de bonus en slijtage van deze kopie (controle 23-12-2026). */
                const std::uint64_t now = coop::clock::NowMs();
                if (coop::game::PauseReasons() != 0 || coop::cutscene::IsEventActive()) {
                    d.m_MoreSince = 0;
                    return;
                }
                if (d.m_MoreSince == 0)
                    d.m_MoreSince = now;
                if (now - d.m_MoreSince < MoreSettledMs)
                    return;
            }
            d.m_MoreSince = 0;
            d.m_InPouch = count;
            d.m_Recount = false;
            if (IsWeaponCopy(d))
                d.m_KnownN = coop::game::ListPouchWeapons(d.m_Name, d.m_Known, 32);
        }

        /* Ons voorwerp ligt er nog, maar de partner kwam net binnen, heeft geladen of was ver weg : nog eens melden. */
        void Retell(Drop& d, const coop::session::SpatialScope& scope, const float peer[3]) {
            const float dx = d.m_Pos[0] - peer[0], dy = d.m_Pos[1] - peer[1], dz = d.m_Pos[2] - peer[2];
            const float dist = std::sqrt(dx * dx + dy * dy + dz * dz);
            if (dist > DropForgetRange)
                d.m_ToldTrack = 0;
            if (dist > DropShareRange || d.m_ToldTrack == scope.m_PeerTrack)
                return;
            Gift g;
            g.m_Kind = Gift::Kind::Drop;
            g.m_Quiet = true;
            g.m_DropScope = scope;
            std::memcpy(g.m_Name, d.m_Name, sizeof(g.m_Name));
            int life = 0;
            g.m_Value = std::strncmp(d.m_Name, "Weapon_", 7) == 0 && coop::game::GetActorLifeValue(d.m_Actor, life) && life > 0 ? life : d.m_Value;
            g.m_DropId = d.m_Id;
            g.m_Owner = d.m_Owner;
            g.m_BonusFlags = d.m_Bonus.m_Flags;
            g.m_BonusValue = d.m_Bonus.m_Value;
            std::memcpy(g.m_Pos, d.m_Pos, sizeof(g.m_Pos));
            if (!g_GiftOut.Push(g))
                return;
            d.m_ToldTrack = scope.m_PeerTrack;
            if (s_DropLogs++ < 200)
                Logging.Log("[botw-coop] object op de grond : %s nr.%x ligt er nog, gemeld aan de partner op %.0f m", d.m_Name, d.m_Id, static_cast<double>(dist));
        }

        /* Hetzelfde met drie of vier spelers : voor elke speler die erbij komt, ook wie niet onze maat is. De melding gaat naar
           iedereen in de scene ; wie het voorwerp al heeft doet er niets mee. */
        void RetellMany(Drop& d, const coop::session::SpatialScope& scope, const char* stage) {
            int told[coop::players::Max] = {};
            bool tell = false;
            float nearest = 0.0f;
            for (int i = 0; i < coop::players::Max; i++) {
                coop::players::Spot spot;
                if (!coop::players::g_Table.SpotAt(i, stage, coop::clock::NowMs(), spot))
                    continue;
                const float dx = d.m_Pos[0] - spot.m_Pos[0], dy = d.m_Pos[1] - spot.m_Pos[1], dz = d.m_Pos[2] - spot.m_Pos[2];
                const float dist = std::sqrt(dx * dx + dy * dy + dz * dz);
                bool known = false;
                for (const int id : d.m_Told)
                    known |= id == spot.m_Id;
                if (dist > DropForgetRange || (!known && dist > DropShareRange))
                    continue;
                told[i] = spot.m_Id;
                if (!known) {
                    tell = true;
                    nearest = dist;
                }
            }
            if (tell) {
                d.m_ToldTrack = 0;
                const float here[3] = { d.m_Pos[0], d.m_Pos[1], d.m_Pos[2] };
                Retell(d, scope, here);
                if (d.m_ToldTrack == 0)
                    return; /* wachtrij vol : volgende keer */
                if (s_DropLogs++ < 200)
                    Logging.Log("[botw-coop] object op de grond : nr.%x ook voor een speler op %.0f m", d.m_Id, static_cast<double>(nearest));
            }
            std::memcpy(d.m_Told, told, sizeof(told));
        }

        void UpdateDrops(const float link[12]) {
            const auto stage = coop::game::ReadLoadedStage();
            const auto scope = coop::players::WorldScope(stage);
            coop::session::Sample before, peer;
            std::uint64_t updates = 0;
            const bool many = coop::players::Many();
            const bool partner = scope.m_PeerTrack != 0 && (many || (coop::session::g_Remote.Snapshot(before, peer, updates)
                && coop::clock::NowMs() - peer.m_TimeMs < 2000));
            const float peerPos[3] = { peer.m_Mtx[3], peer.m_Mtx[7], peer.m_Mtx[11] };
            const float* me = &link[0];
            int pouchN = -1;
            s_DropScans++;
            for (Drop& d : s_Drops) {
                if (d.m_Dying) {
                    if (!coop::game::IsActorListed(d.m_Actor))
                        d = Drop {};
                    continue;
                }
                if (d.m_Pending) {
                    SameNameCtx ctx { d.m_Name, { d.m_Pos[0], d.m_Pos[1], d.m_Pos[2] }, &d, {}, 0 };
                    coop::game::ForEachListedActor(CollectSameName, &ctx);
                    if (ctx.m_Count > 0) {
                        d.m_Pending = false;
                        d.m_Actor = ctx.m_Found[0];
                        if (d.m_Cancelled) {
                            coop::game::DeleteActor(d.m_Actor);
                            Logging.Log("[botw-coop] object op de grond : kopie van %s direct na het aanmaken weggehaald (al opgepakt)", d.m_Name);
                            MarkDying(d);
                            continue;
                        }
                        /* Nombre de reference des maintenant : ramassee avant le releve suivant, elle serait
                           sinon perdue de vue sans annonce (relecture Codex). */
                        NoteBaseline(d, pouchN);
                        int life = 0;
                        const bool weapon = std::strncmp(d.m_Name, "Weapon_", 7) == 0;
                        const bool set = weapon && coop::game::SetActorLifeValue(d.m_Actor, d.m_Value);
                        coop::game::GetActorLifeValue(d.m_Actor, life);
                        Logging.Log("[botw-coop] object op de grond : kopie van %s gemaakt (%d meting(en)), duurzaamheid %s -> %d", d.m_Name, d.m_Wait,
                            weapon ? (set ? "geschreven" : "NIET GESCHREVEN") : "sans objet", life);
                    } else if (++d.m_Wait > DropWaitScans) {
                        Logging.Log("[botw-coop] object op de grond : kopie van %s niet gevonden na 10 s, opgegeven", d.m_Name);
                        d = Drop {};
                    }
                    continue;
                }
                if (d.m_Actor == 0)
                    continue;
                const bool listed = coop::game::IsActorListed(d.m_Actor) && coop::game::GetActorState(d.m_Actor) != 3
                    && std::strcmp(coop::game::GetActorName(d.m_Actor), d.m_Name) == 0;
                bool worn = false;
                if (listed) {
                    float m[12], rel[12];
                    coop::game::GetActorMtx(d.m_Actor, m);
                    Relative(link, m, rel);
                    worn = IsWornRel(rel); /* dans les mains ? a confirmer par l'inventaire */
                    if (!worn) {
                        d.m_Pos[0] = m[3];
                        d.m_Pos[1] = m[7];
                        d.m_Pos[2] = m[11];
                        /* Durabilite actuelle de la copie au sol (une arme en bois qui brule en perd) : c'est elle
                           qu'on reecrit apres le ramassage, pas celle du lacher (relecture Codex). */
                        int life = 0;
                        if (IsWeaponCopy(d) && coop::game::GetActorLifeValue(d.m_Actor, life) && life > 0)
                            d.m_Value = life;
                    }
                }
                const float dx = d.m_Pos[0] - me[3], dy = d.m_Pos[1] - me[7], dz = d.m_Pos[2] - me[11];
                const float dist = std::sqrt(dx * dx + dy * dy + dz * dz);
#if defined(COOP_TEST_DESTROY)
                /* Essai (jamais dans la build a jouer) : la copie d'une arme du partenaire, a portee de main, est
                   detruite 5 s apres sa creation, comme une arme en bois qui brule : verifie l'annonce « detruit ». */
                if (listed && !worn && IsWeaponCopy(d) && dist <= PickRange && ++d.m_Wait == 50) {
                    Logging.Log("[botw-coop] object op de grond : TEST, kopie van %s vernietigd vlak bij ons", d.m_Name);
                    coop::game::DeleteActor(d.m_Actor);
                }
#endif
                if (listed && !worn) {
                    d.m_GoneScans = 0;
                    if (partner && d.m_Owner == coop::session::g_LocalId) {
                        if (many)
                            RetellMany(d, scope, stage.m_Key);
                        else
                            Retell(d, scope, peerPos);
                    }
                    if (dist < 4.0f) /* a portee de main : releve avant un eventuel ramassage */
                        NoteBaseline(d, pouchN);
                    else
                        d.m_Recount = true;
                    continue;
                }
                if (dist > PickRange) {
                    if (listed)
                        continue;
                    if (s_DropLogs++ < 40)
                        Logging.Log("[botw-coop] object op de grond : %s verdwenen op %.0f m van ons (hier niet opgepakt), niet aangekondigd", d.m_Name,
                            static_cast<double>(dist));
                    d = Drop {};
                    continue;
                }
                /* Disparu (ou dans les mains) pres de nous : ramasse si l'inventaire en a gagne un exemplaire
                   (le jeu peut le compter une image apres : jusqu'a 1 s d'attente). Disparu sans entrer dans
                   l'inventaire (arme en bois brulee...) : detruit, annonce aussi pour que l'autre copie parte. */
                const int now = CountInPouch(d.m_Name, PouchNow(pouchN));
                const bool gained = d.m_InPouch >= 0 && now > d.m_InPouch;
                if (d.m_PeerPicked && (gained || (!listed && d.m_GoneScans >= 10))) {
                    /* L'autre l'a deja annoncee ramassee : rien a annoncer ; si nous l'avons aussi, doublon. */
                    if (gained) {
                        const std::uintptr_t item = IsWeaponCopy(d) && d.m_KnownN >= 0
                            ? coop::game::FindNewPouchWeapon(d.m_Name, d.m_Known, d.m_KnownN) : 0;
                        ResolveDuplicate(d.m_Name, item, d.m_Owner, d.m_Owner);
                    }
                    d = Drop {};
                    continue;
                }
                if (!gained && ++d.m_GoneScans <= 10)
                    continue;
                if (!gained && listed) {
                    d.m_GoneScans = 0; /* toujours la (pente a cote de Link) : on continue de la suivre */
                    continue;
                }
                /* Copie d'une arme ramassee : le jeu l'a rangee avec la durabilite de l'acteur et sans bonus ; on
                   lui donne ceux de l'arme lachee, sur l'objet tout juste arrive (absent du releve d'avant). Jusqu'a
                   1 s d'essais (l'inventaire peut le montrer un releve plus tard), puis annonce quand meme. */
                if (gained && IsWeaponCopy(d) && d.m_PatchTries >= 0) {
                    if (d.m_PickedItem == 0 && d.m_KnownN >= 0)
                        d.m_PickedItem = coop::game::FindNewPouchWeapon(d.m_Name, d.m_Known, d.m_KnownN);
                    int oldValue = -1;
                    const bool ok = d.m_KnownN >= 0
                        && coop::game::PatchPouchWeapon(d.m_Name, d.m_Known, d.m_KnownN, d.m_Value, d.m_Bonus, oldValue);
                    if (!ok && ++d.m_PatchTries <= 10)
                        continue;
                    /* Recopie dans les donnees de sauvegarde : sinon le bonus etait perdu au rechargement (gd9). */
                    const bool saved = ok && coop::game::SavePouchToGameData();
                    Logging.Log("[botw-coop] object op de grond : %s opgepakt, duurzaamheid %d -> %d en bonus %x/%d %s%s", d.m_Name, oldValue, d.m_Value,
                        d.m_Bonus.m_Flags, d.m_Bonus.m_Value, ok ? "op het voorwerp in de tas gezet" : "NIET GEZET (aangekomen voorwerp niet gevonden)",
                        ok ? (saved ? ", overgenomen in de save" : ", NIET overgenomen in de save") : "");
                    d.m_PatchTries = -1; /* fait (ou abandonne) : pas deux fois si l'annonce doit attendre */
                }
                {
                    Gift pick;
                    pick.m_Kind = Gift::Kind::Pick;
                    pick.m_DropId = d.m_Id;
                    pick.m_Owner = d.m_Owner;
                    pick.m_Reason = gained ? 0 : 1;
                    std::memcpy(pick.m_Name, d.m_Name, sizeof(pick.m_Name));
                    if (!g_GiftOut.Push(pick))
                        continue; /* file pleine : au releve suivant */
                    if (gained) {
                        for (Drop& other : s_Drops) /* dit exemplaar telt niet voor een tweede dat hier nog ligt */
                            if (&other != &d && std::strcmp(other.m_Name, d.m_Name) == 0)
                                other.m_Recount = true;
                        Logging.Log("[botw-coop] object op de grond : %s (nr.%x van speler %d) hier opgepakt, op %.1f m, inventaris %d -> %d -> aangekondigd",
                            d.m_Name, d.m_Id, d.m_Owner, static_cast<double>(dist), d.m_InPouch, now);
                        Picked& p = s_Picked[s_PickedNext++ % 8];
                        p = Picked {};
                        p.m_Owner = d.m_Owner;
                        p.m_Id = d.m_Id;
                        p.m_Scan = s_DropScans;
                        std::memcpy(p.m_Name, d.m_Name, sizeof(p.m_Name));
                        p.m_Item = d.m_PickedItem;
                    } else {
                        Logging.Log("[botw-coop] object op de grond : %s (nr.%x van speler %d) verdwenen op %.1f m zonder de inventaris in te gaan (%d -> %d) : "
                            "vernietigd -> aangekondigd", d.m_Name, d.m_Id, d.m_Owner, static_cast<double>(dist), d.m_InPouch, now);
                    }
                }
                d = Drop {};
            }
        }

        /* Dons recus du partenaire : ajoutes a l'inventaire. */
        void ApplyIncomingGifts() {
            if (!coop::game::IsWorldReady())
                return;
            Gift g;
            while (g_GiftIn.Pop(g)) {
                if (g.m_Kind == Gift::Kind::Drop) {
                    const auto stage = coop::game::ReadLoadedStage();
                    if (g.m_DropScope.Matches(coop::players::WorldScope(stage)))
                        ReceiveDrop(g);
                    continue;
                }
                if (g.m_Kind == Gift::Kind::Pick) {
                    ReceivePick(g);
                    continue;
                }
                int before = -1, after = -1;
                coop::game::WeaponBonus bonus { g.m_BonusFlags, g.m_BonusValue };
                const bool ok = coop::game::AddInventoryItem(g.m_Name, g.m_Value, before, after, &bonus);
                Logging.Log("[botw-coop] gift : %s (waarde %d, bonus %x/%d) ontvangen van speler %d -> inventaris %s, objecten %d -> %d", g.m_Name,
                    g.m_Value, g.m_BonusFlags, g.m_BonusValue, g.m_From, ok ? "ok" : "MISLUKT", before, after);
#if defined(COOP_TEST_BONUS) || defined(COOP_TEST_GIVE)
                /* Essai : relecture de l'objet recu dans l'inventaire (bonus, nombre). */
                const int n = coop::game::ReadPouch(s_MatRead, MatMax, WeaponTypes | MatTypes);
                for (int i = 0; i < n; i++)
                    if (std::strcmp(s_MatRead[i].m_Name, g.m_Name) == 0)
                        Logging.Log("[botw-coop] gift : teruggelezen in de inventaris %s waarde=%d bonus=%x/%d", s_MatRead[i].m_Name,
                            s_MatRead[i].m_Value, s_MatRead[i].m_Bonus.m_Flags, s_MatRead[i].m_Bonus.m_Value);
#endif
                char msg[160];
                std::snprintf(msg, sizeof(msg), Tr("Cadeau van %s: %s", "Gift from %s: %s"), coop::net_probe::Name(g.m_From).c, coop::notify::ItemName(g.m_Name));
                coop::notify::Post(msg);
            }
        }

        /* Armes lachees : donnees au partenaire s'il passe a portee. */
        void HandleLetGo(const float link[12]) {
            coop::session::Sample prev, last;
            std::uint64_t updates = 0;
            const bool partner = coop::session::g_Remote.Snapshot(prev, last, updates)
                && coop::clock::NowMs() - last.m_TimeMs < 2000;
            for (LetGo& lg : s_LetGo) {
                if (lg.m_Actor == 0)
                    continue;
                if (++lg.m_Scans > LetGoScans || !coop::game::IsActorListed(lg.m_Actor) || coop::game::GetActorState(lg.m_Actor) == 3
                    || std::strcmp(coop::game::GetActorName(lg.m_Actor), lg.m_Name) != 0) {
                    lg = LetGo {};
                    continue;
                }
                float m[12], rel[12];
                coop::game::GetActorMtx(lg.m_Actor, m);
                Relative(link, m, rel);
                if (IsWornRel(rel)) { /* revenue sur Link (ramassee, ou arme maniee) */
                    lg = LetGo {};
                    continue;
                }
                const float mx = m[3] - lg.m_Pos[0], my = m[7] - lg.m_Pos[1], mz = m[11] - lg.m_Pos[2];
                lg.m_Still = mx * mx + my * my + mz * mz < 0.03f * 0.03f ? lg.m_Still + 1 : 0;
                lg.m_Pos[0] = m[3];
                lg.m_Pos[1] = m[7];
                lg.m_Pos[2] = m[11];
                /* Une arme n'est donnee que si l'inventaire l'a perdue : une arme du decor qui traverse la
                   zone « portee » quand Link passe pres d'elle n'est pas a lui (essai bw4,
                   Weapon_Sword_019 « a quitte Link »). La sortie est vue jusqu'a ~2 s apres le lacher. */
                if (!lg.m_FromPouch && std::strncmp(lg.m_Name, "Weapon_", 7) == 0) {
                    if (!RecentlyRemoved(lg.m_Name))
                        continue;
                    lg.m_FromPouch = TakeRemoved(lg.m_Name, lg.m_Bonus);
                }
                if (lg.m_Still < StillScans || coop::session::g_LocalId == 0 || DropTracked(lg.m_Actor))
                    continue;
                /* Immobile au sol : partage avec le partenaire s'il est assez pres pour que la zone soit
                   chargee chez lui (avant : retire et donne dans son inventaire a moins de 3 m, NOTES 5.38). */
                const float dx = m[3] - last.m_Mtx[3], dy = m[7] - last.m_Mtx[7], dz = m[11] - last.m_Mtx[11];
                const float toPartner = std::sqrt(dx * dx + dy * dy + dz * dz);
                const bool far = !partner || toPartner > DropShareRange; /* onthouden ; Retell meldt het als hij in de buurt komt */
                Drop* d = FreeDrop();
                if (d == nullptr)
                    continue;
                Gift g;
                g.m_Kind = Gift::Kind::Drop;
                g.m_DropScope = coop::players::WorldScope(coop::game::ReadLoadedStage());
                if (!far && g.m_DropScope.m_StageRevision == 0)
                    continue;
                std::strncpy(g.m_Name, lg.m_Name, sizeof(g.m_Name) - 1);
                /* Arme : sa durabilite ; materiau : un exemplaire (un acteur = un objet). */
                if (std::strncmp(lg.m_Name, "Weapon_", 7) != 0 || !coop::game::GetActorLifeValue(lg.m_Actor, g.m_Value) || g.m_Value <= 0)
                    g.m_Value = 1;
                g.m_DropId = s_NextDropId;
                g.m_Owner = coop::session::g_LocalId;
                if (lg.m_Quiet && std::strncmp(lg.m_Name, "Weapon_", 7) == 0)
                    coop::game::GetWeaponActorBonus(lg.m_Actor, lg.m_Bonus); /* buit : was nooit in onze tas */
                g.m_BonusFlags = lg.m_Bonus.m_Flags; /* repose sur la copie quand le partenaire la ramasse */
                g.m_BonusValue = lg.m_Bonus.m_Value;
                std::memcpy(g.m_Pos, &lg.m_Pos[0], sizeof(g.m_Pos));
                g.m_Quiet = lg.m_Quiet;
                if (!far && !g_GiftOut.Push(g))
                    continue; /* file pleine : on reessaiera au releve suivant */
                s_NextDropId++;
                *d = Drop {};
                d->m_Actor = lg.m_Actor;
                d->m_Owner = g.m_Owner;
                d->m_Id = g.m_DropId;
                std::memcpy(d->m_Name, g.m_Name, sizeof(d->m_Name));
                std::memcpy(d->m_Pos, g.m_Pos, sizeof(d->m_Pos));
                d->m_Value = g.m_Value;
                d->m_Bonus = lg.m_Bonus;
                d->m_Quiet = lg.m_Quiet;
                d->m_ToldTrack = far ? 0 : g.m_DropScope.m_PeerTrack;
                int pouchN = -1;
                d->m_InPouch = CountInPouch(d->m_Name, PouchNow(pouchN));
                Logging.Log("[botw-coop] object op de grond : %s (waarde %d, bonus %x/%d) %s op (%.1f, %.1f, %.1f), %s nr.%x, partner op %.1f m",
                    g.m_Name, g.m_Value, lg.m_Bonus.m_Flags, lg.m_Bonus.m_Value, lg.m_Quiet ? "buit" : "laten vallen", static_cast<double>(g.m_Pos[0]),
                    static_cast<double>(g.m_Pos[1]), static_cast<double>(g.m_Pos[2]), far ? "nog te ver, later gemeld" : "gedeeld", g.m_DropId, static_cast<double>(toPartner));
                lg = LetGo {};
            }
        }

        /* Alles wat Link kan dragen : ook FastSlot vindt alleen wat CollectNear eerder zag. */
        bool IsCarried(const char* name) {
            return std::strncmp(name, "Weapon_", 7) == 0 || std::strncmp(name, "Item_", 5) == 0 || IsArrowName(name);
        }

        bool CollectNear(const coop::game::ActorInfo& info, void* user) {
            auto& ctx = *static_cast<NearCtx*>(user);
            const bool weapon = std::strncmp(info.m_Name, "Weapon_", 7) == 0;
            const bool item = !weapon && std::strncmp(info.m_Name, "Item_", 5) == 0;
            const bool arrow = !weapon && !item && IsArrowName(info.m_Name);
            if (!weapon && !item && !arrow)
                return false;
            const float dx = info.m_Pos[0] - ctx.m_Pos[0], dy = info.m_Pos[1] - ctx.m_Pos[1], dz = info.m_Pos[2] - ctx.m_Pos[2];
            if (dx * dx + dy * dy + dz * dz > 3.0f * 3.0f)
                return false;
            if (arrow) {
                const float hx = info.m_Pos[0] - ctx.m_Draw[0], hy = info.m_Pos[1] - ctx.m_Draw[1], hz = info.m_Pos[2] - ctx.m_Draw[2];
                const float d = hx * hx + hy * hy + hz * hz;
                if (ctx.m_Arrow == 0 || d < ctx.m_ArrowDist) {
                    ctx.m_Arrow = info.m_Actor;
                    ctx.m_ArrowDist = d;
                }
            } else if (item && std::strcmp(info.m_Name, SlateActor) == 0)
                ctx.m_Slate = info.m_Actor;
            else if (weapon && ctx.m_Count < MaxNear)
                ctx.m_Actors[ctx.m_Count++] = info.m_Actor;
            else if (item && ctx.m_ItemCount < MaxNear)
                ctx.m_Items[ctx.m_ItemCount++] = info.m_Actor;
            return false;
        }

        /* ---- Partenaire ---- */

        enum class SlotState { None, Idle, Requested, Alive, Failed, GaveUp };
        std::uint64_t s_Frames = 0;

        struct Shown {
            std::uint32_t m_Crc = 0;
            const char* m_Name = nullptr;
            SlotState m_State = SlotState::None;
            std::uintptr_t m_Actor = 0;
            std::uint64_t m_Since = 0;
            float m_RequestPos[3] = {};
            int m_Failures = 0;
            const char* m_Sequence = nullptr; /* boog : laatst gestarte reeks */
            coop::champion_fx::Handle m_Glow; /* pijl : licht aan de punt ; brandend wapen : de vlam */
            const char* m_GlowName = nullptr;
            std::uint64_t m_GlowAt = 0;
        };

        /* Vlammen van de partner in onze wereld, elk beeld opnieuw (OnFramePuppet). */
        struct Flame {
            coop::flame_rules::Shape m_Shape;
            std::uint8_t m_Fire = 0;
            std::uint64_t m_AtMs = 0;
        };
        Flame s_Flames[Slots];
        constexpr std::uint64_t FlameFreshMs = 250;  /* geen pop meer : ook geen vlam meer */
        constexpr std::uint64_t FireNewsMs = 1500;   /* WPN komt 10 keer per seconde ; stil (laden, weg) = uit */

        /* Het spel laat houten dingen ook niet meteen vlam vatten. Een zwaai telt alleen met een fakkel (SwingTorch). */
        constexpr int WarmScans = 7;                 /* ~0,7 s achter elkaar (ScanEvery) */
        constexpr std::uint64_t RelightMs = 10000;   /* gaat het meteen weer uit (regen, water) : niet blijven aansteken */

        struct Warm {
            std::uintptr_t m_Actor = 0;
            int m_Scans = 0;
            std::uint64_t m_SeenMs = 0, m_WaitMs = 0;
        };
        Warm s_Warm[4];

        std::uint8_t FireOf(std::uintptr_t actor, const char* name) {
            if (coop::flame_rules::ShapeOf(name).m_Radius <= 0.0f || coop::game::GetActorState(actor) != 1)
                return 0;
            const int fire = coop::game::GetActorFire(actor);
            return fire > 0 ? static_cast<std::uint8_t>(fire) : 0;
        }

        Warm& WarmOf(std::uintptr_t actor, std::uint64_t now) {
            Warm* w = &s_Warm[0];
            for (Warm& o : s_Warm) {
                if (o.m_Actor == actor) {
                    w = &o;
                    break;
                }
                if (o.m_SeenMs < w->m_SeenMs)
                    w = &o;
            }
            if (w->m_Actor != actor || now - w->m_SeenMs > RelightMs) {
                *w = Warm {};
                w->m_Actor = actor;
            }
            w->m_SeenMs = now;
            return *w;
        }

        void Light(Warm& w, std::uintptr_t actor, const char* name, int fire, const char* how) {
            w.m_Scans = 0;
            if (const int own = coop::game::GetActorFire(actor); own == 2 || own == fire)
                return;
            w.m_WaitMs = coop::clock::NowMs() + RelightMs;
            const int rc = coop::game::IgniteWood(actor, fire == 2);
            static int s_Logs = 0;
            if (s_Logs++ < 60)
                Logging.Log("[botw-coop] vuur : %s in onze hand aan de %svlam van de partner (%s) : %s", name, fire == 2 ? "blauwe " : "", how,
                    rc > 0 ? "aangestoken" : rc == 0 ? "vat geen vlam" : "onleesbaar");
        }

        /* Fakkel in Links hand, bijna elk beeld (FastSlot) : een zwaai door de vlam van de partner telt meteen. */
        void SwingTorch(std::uintptr_t actor, const char* name, const float rel[12], const float world[12]) {
            static std::uintptr_t s_Actor = 0;
            static std::uint64_t s_Frame = 0;
            static coop::flame_rules::Shape s_Rel, s_World;
            const auto shape = coop::flame_rules::ShapeOf(name);
            const auto r = coop::flame_rules::Place(shape, rel), at = coop::flame_rules::Place(shape, world);
            const std::uint64_t past = s_LocalFrames - s_Frame;
            const bool swings = s_Actor == actor && past <= 6 && coop::flame_rules::Swings(s_Rel.m_A, r.m_A, static_cast<int>(past));
            const auto path = coop::flame_rules::Path(s_World, at);
            s_Actor = actor;
            s_Frame = s_LocalFrames;
            s_Rel = r;
            s_World = at;
            if (!swings || coop::game::GetActorState(actor) != 1)
                return;
            const std::uint64_t now = coop::clock::NowMs();
            const bool out = coop::game::GetActorFire(actor) == 0;
            for (const Flame& f : s_Flames)
                if (f.m_Fire != 0 && now - f.m_AtMs <= FlameFreshMs
                    && (coop::flame_rules::Touches(f.m_Shape, path) || (out && coop::flame_rules::TorchNear(f.m_Shape, path)))) {
                    if (Warm& w = WarmOf(actor, now); now >= w.m_WaitMs)
                        Light(w, actor, name, f.m_Fire, "zwaai");
                    return;
                }
        }

        /* Iets dat Link vasthoudt, net in de acteurlijst gezien : houdt hij het in een vlam van de partner ? */
        void WarmHeld(std::uintptr_t actor, const char* name) {
            const auto shape = coop::flame_rules::ShapeOf(name);
            if (shape.m_Radius <= 0.0f || coop::game::GetActorState(actor) != 1)
                return;
            const std::uint64_t now = coop::clock::NowMs();
            Warm* const w = &WarmOf(actor, now);
            /* Een fakkel die al brandt wordt alleen blauw als hij de blauwe vlam echt raakt. */
            const bool torchOut = coop::flame_rules::IsTorch(name) && coop::game::GetActorFire(actor) == 0;
            float m[12];
            coop::game::GetActorMtx(actor, m);
            const auto thing = coop::flame_rules::Place(shape, m);
            int fire = 0;
            float nearest = 1e9f;
            for (const Flame& f : s_Flames)
                if (f.m_Fire != 0 && now - f.m_AtMs <= FlameFreshMs) {
                    nearest = std::fmin(nearest, coop::flame_rules::Dist2(f.m_Shape, thing));
                    if (fire == 0 && (coop::flame_rules::Touches(f.m_Shape, thing) || (torchOut && coop::flame_rules::TorchNear(f.m_Shape, thing))))
                        fire = f.m_Fire;
                }
#if defined(COOP_TEST_KIT)
            static std::uint64_t s_MeasureMs = 0;
            if (nearest < 9.0f && now - s_MeasureMs > 2000) {
                s_MeasureMs = now;
                Logging.Log("[botw-coop] vuurmeting : %s in onze hand op %.2f m van de vlam van de partner, raakt %d, wacht %d, brandt %d", name,
                    static_cast<double>(std::sqrt(nearest)), fire != 0, w->m_Scans, coop::game::GetActorFire(actor));
            }
#endif
            if (fire == 0 || now < w->m_WaitMs) {
                w->m_Scans = 0;
                return;
            }
            if (++w->m_Scans >= WarmScans)
                Light(*w, actor, name, fire, "erin gehouden");
        }

        /* Naam van het effect dat het spel zelf aan de punt van een pijl zet (ELink2DB 1.9.0) ; nullptr : geen. */
        const char* ArrowGlow(const char* name) {
            if (std::strcmp(name, "CoopWeapon_NormalArrow") == 0)
                return nullptr;
            return std::strcmp(name, "CoopWeapon_BombArrow_A") == 0 ? "Spark" : "ArrowHead";
        }

        void UpdateGlow(Shown& sh, const char* effect) {
            if (effect != sh.m_GlowName) {
                coop::champion_fx::Fade(sh.m_Glow);
                sh.m_GlowName = effect;
                sh.m_GlowAt = 0;
            }
            if (effect == nullptr)
                return;
            if (coop::champion_fx::Alive(sh.m_Glow) || (sh.m_GlowAt != 0 && s_Frames - sh.m_GlowAt < 30))
                return;
            sh.m_GlowAt = s_Frames;
            const auto user = coop::champion_fx::EffectUser(sh.m_Actor);
            if (user == 0)
                return;
            sh.m_Glow = {};
            coop::champion_fx::Create(user, effect, sh.m_Glow);
            static int s_Logs = 0;
            if (s_Logs++ < 20)
                Logging.Log("[botw-coop] wapens van de partner : licht %s op %s %s", effect, sh.m_Name, sh.m_Glow.m_Effect != 0 ? "aan" : "mislukt");
        }

        Shown s_Shown[Slots];
        bool IsPuppetCopy(std::uintptr_t actor) {
            for (const Shown& sh : s_Shown)
                if (sh.m_Actor == actor)
                    return true;
            return false;
        }

        /* ---- Buit van een vijand die wij versloegen (NoteKill) ---- */
        constexpr std::uint64_t LootScans = 150;  /* 15 s : zo lang na zijn dood kan er buit vallen */
        constexpr float LootRadius = 8.0f;
        struct Kill {
            float         m_Pos[3] = {};
            std::uint64_t m_Scan = 0; /* 0 = leeg */
            bool          m_OwnLoot = false;
        };
        Kill s_Kills[12];
        std::uint32_t s_NextKill = 0;
        struct LootCtx {
            std::uintptr_t m_Found[8];
            int            m_Count;
        };

        bool CollectLoot(const coop::game::ActorInfo& info, void* user) {
            auto& ctx = *static_cast<LootCtx*>(user);
            if (info.m_HashId != 0 || info.m_Name == nullptr
                || (std::strncmp(info.m_Name, "Item_", 5) != 0 && std::strncmp(info.m_Name, "Weapon_", 7) != 0)
                || std::strcmp(info.m_Name, SlateActor) == 0 || std::strstr(info.m_Name, "heath") != nullptr)
                return false;
            const Kill* nearest = nullptr;
            float best = LootRadius * LootRadius;
            for (const Kill& k : s_Kills) {
                if (k.m_Scan == 0 || s_DropScans - k.m_Scan > LootScans)
                    continue;
                const float dx = info.m_Pos[0] - k.m_Pos[0], dy = info.m_Pos[1] - k.m_Pos[1], dz = info.m_Pos[2] - k.m_Pos[2];
                if (const float d = dx * dx + dy * dy + dz * dz; d <= best) {
                    best = d;
                    nearest = &k;
                }
            }
            if (nearest == nullptr || nearest->m_OwnLoot)
                return false;
            for (const LetGo& lg : s_LetGo)
                if (lg.m_Actor == info.m_Actor)
                    return false;
            if (DropTracked(info.m_Actor) || IsPuppetCopy(info.m_Actor) || IsPartnerDropCopy(info.m_Actor, info.m_Name))
                return false;
            ctx.m_Found[ctx.m_Count++] = info.m_Actor;
            return ctx.m_Count == static_cast<int>(sizeof(ctx.m_Found) / sizeof(ctx.m_Found[0]));
        }

        void WatchLoot(const float link[12]) {
            bool any = false;
            for (const Kill& k : s_Kills)
                any |= k.m_Scan != 0 && !k.m_OwnLoot && s_DropScans - k.m_Scan <= LootScans;
            if (!any || !coop::session::g_Remote.IsActive())
                return;
            LootCtx ctx {};
            coop::game::ForEachListedActor(CollectLoot, &ctx);
            for (int i = 0; i < ctx.m_Count; i++) {
                float m[12], rel[12];
                coop::game::GetActorMtx(ctx.m_Found[i], m);
                Relative(link, m, rel);
                const float at[3] = { m[3], m[7], m[11] };
                const char* name = coop::game::GetActorName(ctx.m_Found[i]);
                if (IsWornRel(rel) || (std::strncmp(name, "Weapon_", 7) == 0 && HeldByEnemy(at)))
                    continue;
                for (LetGo& lg : s_LetGo)
                    if (lg.m_Actor == 0) {
                        lg = LetGo {};
                        lg.m_Actor = ctx.m_Found[i];
                        std::strncpy(lg.m_Name, name, sizeof(lg.m_Name) - 1);
                        lg.m_FromPouch = lg.m_Quiet = true;
                        break;
                    }
            }
        }
        std::uint64_t s_ArrowFrame = 0;          /* laatste beeld waarop de partner een pijl op de boog had */
        std::uint64_t s_SlateSeen = 0;           /* idem voor zijn Sheikah Slate */
        std::uint32_t s_BowActions = 0;
        std::uint64_t s_BowShotFrame = 0;

        /* Boog van de partner : pees en bladen, zoals het spel ze bij Link beweegt (reeksen uit build_puppet.py). */
        const char* BowSequence() {
            const std::uint8_t told = coop::anim_state::g_Remote.load();
            const std::uint8_t hold = coop::anim_state::g_RemoteHold.load(std::memory_order_relaxed);
            /* Elke nieuwe actie : na een schot in de sprong komt de landing vaak in hetzelfde beeld binnen. */
            const std::uint32_t actions = coop::anim_state::g_RemoteActions.load(std::memory_order_acquire);
            for (s_BowActions = coop::anim_state::FirstUnread(s_BowActions, actions, 8); s_BowActions != actions; s_BowActions++)
                if (coop::anim_state::g_RemoteRing[s_BowActions % coop::anim_state::ActionRing].load(std::memory_order_relaxed) == coop::anim_state::ActBowShoot)
                    s_BowShotFrame = s_Frames;
            if (s_BowShotFrame != 0 && s_Frames - s_BowShotFrame < 12)
                return "Shoot";
            if (s_ArrowFrame != 0 && s_Frames - s_ArrowFrame < 3)
                return "Draw";
            return told == coop::anim_state::Aim || told == coop::anim_state::SneakAim || hold == coop::anim_state::HoldRideAim
                || hold == coop::anim_state::HoldAirAim || hold == coop::anim_state::HoldSurfAim ? "Draw" : "Wait";
        }
        float s_SlateMtx[12] = {};
        std::uint64_t s_SlateFrame = 0;
        int s_RemoteLogs = 0;

        /* Alleen adressen vergelijken : de acteurs zelf niet lezen, dit loopt elk beeld (drukke dorpen). */
        void RefreshListed(bool listed[Slots]) {
            for (int s = 0; s < Slots; s++) {
                const auto actor = s_Shown[s].m_Actor;
                listed[s] = actor != 0 && coop::game::IsActorListed(actor) && coop::game::GetActorState(actor) != 3;
            }
        }

    }

    namespace {

        /* Aanval gestart ? Dan zolang de clip duurt elk beeld meten. */
        void UpdateFast() {
            const auto acts = coop::anim_state::g_LocalActions.load(std::memory_order_acquire);
            if (acts != s_FastSeen) {
                s_FastSeen = acts;
                const int code = coop::anim_state::g_LocalAction.load(std::memory_order_relaxed);
                int holdMs = 0;
                /* 1..9 en 18..29 : slagen en boog (anim_state.cpp, Actions). */
                if (((code >= 1 && code <= 9) || (code >= 18 && code <= 29) || code == coop::anim_state::ActRideCutLeft)
                    && coop::anim_state::ActionSequence(static_cast<std::uint8_t>(code), holdMs) != nullptr)
                    s_FastUntil = s_LocalFrames + static_cast<std::uint64_t>(holdMs) * 30 / 1000 + 3;
            }
            /* Surfen : het schild ligt onder de voeten en helt met de grond mee, dus ook elk beeld. Zo ook de Slate in de hand :
               de straal van Magnesis begint eraan (rune_share.cpp). */
            const bool moving = coop::anim_state::Local() == coop::anim_state::Surf || Aiming() /* boog en pijl volgen het richten */
                || coop::anim_state::HoldsSlate(coop::anim_state::Shown());
            g_LocalFast.store((moving || s_LocalFrames < s_FastUntil) && coop::session::g_Remote.IsActive(), std::memory_order_relaxed);
        }

        /* Tussen twee volledige metingen : alleen de stand van de al bekende wapens, verder niets bijwerken. */
        std::uint32_t s_ArrowLogs = 0;

        /* Handen van Link : Weapon_L en Weapon_R van zijn model, waar het spel een vastgehouden voorwerp aan hangt.
           De derde is zijn riem, alleen voor de Sheikah Slate. */
        constexpr int Hip = 2, Spots = 3;
        constexpr const char* HandBones[Spots] = { "Weapon_L", "Weapon_R", "Pod_C" };
        constexpr float HandNear = 0.10f, HandKeep = 0.45f; /* vasthouden : eerst dichtbij, bij een snelle slag loopt het voorwerp iets achter */
        coop::game::Bone s_LocalHand[Spots];
        float s_HandRel[Spots][12] = {};
        bool s_HandOk[Spots] = {};
        std::uint8_t s_HandOf[Slots] = {};
        int s_HandLogs = 0;

        void ReadHands(std::uintptr_t player) {
            for (int h = 0; h < Spots; h++)
                s_HandOk[h] = coop::game::ReadBone(player, HandBones[h], s_LocalHand[h], s_HandRel[h]);
        }

        /*
         * Stand van de Slate aan de riem t.o.v. Pod_C : Item_Conductor.bgparamlist, ShiekerStone (0.125, 0, -0.017 ; draaiing 2, 184,
         * -3 graden, in de volgorde x, y, z). In de hand zijn die waarden allemaal 0 : precies op Weapon_L, net als een wapen.
         */
        constexpr float HipGrip[12] = { -0.9962f, 0.0499f, -0.0714f, 0.125f, 0.0522f, 0.9981f, -0.0312f, 0.0f, 0.0698f, -0.0348f, -0.9970f, -0.017f };

        constexpr std::uint64_t SlateSettleUs = 250000;

        /* Waar hangt Links eigen Slate : 1 linkerhand, 3 riem, 0 ergens anders (op een toren, onderweg van riem naar hand). */
        std::uint8_t SlateSpot(const Pose& p) {
            std::uint8_t spot = 0;
            float off[12] = {};
            if (p.m_Crc != 0) {
                const bool kept = s_HandOf[SlateSlot] == 1;
                const auto at = [&](int bone, const float* grip, float near, float turn) {
                    if (!s_HandOk[bone])
                        return false;
                    float want[12];
                    Compose(s_HandRel[bone], grip, want);
                    Relative(want, p.m_Rel, off);
                    return off[3] * off[3] + off[7] * off[7] + off[11] * off[11] < near * near && off[0] + off[5] + off[10] > turn;
                };
                constexpr float Same[12] = { 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0 };
                /* Bij rennen loopt de gelezen bot een beeld achter, dus ruim ; de draaiing houdt hand en riem uit elkaar. */
                if (at(0, Same, kept ? 0.30f : HandNear, kept ? 2.0f : 2.8f))
                    spot = 1;
                else if (at(Hip, HipGrip, 0.20f, 2.4f))
                    spot = Hip + 1;
            }
            /* Pas wisselen als de nieuwe plek een kwart seconde klopt : in het voetstuk van een toren komt de hand elke paar seconden
               even langs de Slate (gemeten 22-12-2026, 0,15 s). Echt weg telt meteen. */
            static std::uint8_t s_Next = 0;
            static std::uint64_t s_NextSinceUs = 0;
            const std::uint64_t nowUs = coop::clock::NowUs();
            if (spot == s_HandOf[SlateSlot] || spot != s_Next) {
                s_Next = spot;
                s_NextSinceUs = nowUs;
            }
            if (spot != s_HandOf[SlateSlot] && p.m_Crc != 0 && nowUs - s_NextSinceUs < SlateSettleUs)
                return s_HandOf[SlateSlot];
            if (spot != s_HandOf[SlateSlot]) {
                static int s_Logs = 0;
                if (s_Logs++ < 60)
                    Logging.Log("[botw-coop] wapens : Sheikah Slate nu %s ; verschil (%.2f, %.2f, %.2f) m, assen %.2f %.2f %.2f",
                        spot == 1 ? "in de linkerhand" : spot != 0 ? "aan de riem" : p.m_Crc != 0 ? "los" : "weg", static_cast<double>(off[3]),
                        static_cast<double>(off[7]), static_cast<double>(off[11]), static_cast<double>(off[0]), static_cast<double>(off[5]), static_cast<double>(off[10]));
            }
            s_HandOf[SlateSlot] = spot;
            return spot;
        }

        std::uint8_t HandOf(int slot, const Pose& p, const char* name) {
            std::uint8_t hand = 0;
            if (p.m_Crc != 0 && std::strncmp(name, "Weapon_Sheath", 13) != 0 && std::strncmp(name, "Weapon_Quiver", 13) != 0) {
                float best = 1e9f;
                for (int h = 0; h < 2; h++) {
                    if (!s_HandOk[h])
                        continue;
                    const float dx = p.m_Rel[3] - s_HandRel[h][3], dy = p.m_Rel[7] - s_HandRel[h][7], dz = p.m_Rel[11] - s_HandRel[h][11];
                    const float d = std::sqrt(dx * dx + dy * dy + dz * dz);
                    const bool kept = s_HandOf[slot] == h + 1;
                    if (d < best && d < (kept ? HandKeep : HandNear)) {
                        /* Iets dat gedraaid langs de hand komt hangt er niet aan : dat houdt zijn eigen stand (m_Rel). */
                        float off[12];
                        Relative(s_HandRel[h], p.m_Rel, off);
                        if (!kept && off[0] + off[5] + off[10] < 2.8f)
                            continue;
                        best = d;
                        hand = static_cast<std::uint8_t>(h + 1);
                    }
                }
                if (hand != s_HandOf[slot] && s_HandLogs++ < 60) {
                    float off[12] = {};
                    if (hand != 0)
                        Relative(s_HandRel[hand - 1], p.m_Rel, off);
                    Logging.Log("[botw-coop] wapens : %s nu in hand %d (0 = los) ; verschil (%.2f, %.2f, %.2f) m, assen %.2f %.2f %.2f", name, hand,
                        static_cast<double>(off[3]), static_cast<double>(off[7]), static_cast<double>(off[11]), static_cast<double>(off[0]),
                        static_cast<double>(off[5]), static_cast<double>(off[10]));
                }
            }
            s_HandOf[slot] = hand;
            return hand;
        }

        /* Pijl die Link op de boog houdt : dicht bij zijn handen, zonder kaartnummer. */
        bool TakeArrow(std::uintptr_t actor, const char* name, const float link[12]) {
            float m[12];
            coop::game::GetActorMtx(actor, m);
            Pose p;
            Relative(link, m, p.m_Rel);
            const float x = p.m_Rel[3], y = p.m_Rel[7], z = p.m_Rel[11];
            if (y < 0.3f || y > MaxHeight || x * x + z * z > ArrowReach * ArrowReach)
                return false;
            p.m_Crc = Crc32(name);
            if (p.m_Crc != s_Sent[ArrowSlot].m_Crc && s_ArrowLogs++ < 40)
                Logging.Log("[botw-coop] wapens : pijl op de boog : %s op (%.2f, %.2f, %.2f)", name, static_cast<double>(x),
                    static_cast<double>(y), static_cast<double>(z));
            p.m_Hand = HandOf(ArrowSlot, p, name);
            p.m_Fire = s_Sent[ArrowSlot].m_Crc == p.m_Crc && s_SlotActor[ArrowSlot] == actor ? s_Sent[ArrowSlot].m_Fire : 0;
            s_Sent[ArrowSlot] = p;
            s_SlotActor[ArrowSlot] = actor;
            std::strncpy(s_SentNames[ArrowSlot], name, sizeof(s_SentNames[0]) - 1);
            g_Local[ArrowSlot].Write(p);
#if defined(COOP_TEST_SPAWN)
            g_Remote[ArrowSlot].Write(p);
#endif
            return true;
        }

        /* Spullen in Links armen, 10 keer per seconde : elk houdt zijn plek zolang hij het vasthoudt. */
        void ShareHeld(const std::uintptr_t* actors, const char (*names)[48], int count, const float link[12]) {
            static std::uintptr_t s_HeldActor[HeldSlots] = {};
            const auto at = [&](std::uintptr_t actor) {
                for (int i = 0; i < count; i++)
                    if (actors[i] == actor)
                        return i;
                return -1;
            };
            for (auto& a : s_HeldActor)
                if (a != 0 && at(a) < 0)
                    a = 0;
            for (int i = 0; i < count; i++) {
                bool placed = false;
                for (const auto a : s_HeldActor)
                    placed |= a == actors[i];
                for (int k = 0; k < HeldSlots && !placed; k++)
                    if (s_HeldActor[k] == 0) {
                        s_HeldActor[k] = actors[i];
                        placed = true;
                    }
            }
            for (int k = 0; k < HeldSlots; k++) {
                Pose p;
                if (const int i = s_HeldActor[k] != 0 ? at(s_HeldActor[k]) : -1; i >= 0) {
                    float m[12];
                    coop::game::GetActorMtx(s_HeldActor[k], m);
                    Relative(link, m, p.m_Rel);
                    p.m_Crc = Crc32(names[i]);
                }
                if (p.m_Crc == 0 && s_Sent[HeldSlot + k].m_Crc == 0)
                    continue;
                s_Sent[HeldSlot + k] = p;
                g_Local[HeldSlot + k].Write(p);
#if defined(COOP_TEST_SPAWN)
                g_Remote[HeldSlot + k].Write(p);
#endif
            }
        }

        void DropArrow() {
            if (s_Sent[ArrowSlot].m_Crc == 0)
                return;
            s_Sent[ArrowSlot] = Pose {};
            s_SlotActor[ArrowSlot] = 0;
            s_SentNames[ArrowSlot][0] = '\0';
            g_Local[ArrowSlot].Write(Pose {});
#if defined(COOP_TEST_SPAWN)
            g_Remote[ArrowSlot].Write(Pose {});
#endif
        }

        /*
         * Een boog die meer pijlen tegelijk schiet zet ze alle klaar : een in de trekhand, de rest onzichtbaar en dwars in Links lijf
         * (gemeten 23-12-2026 : 0,2 m naast zijn as, vaste stand). Alleen de pijl het dichtst bij de trekhand telt.
         */
        struct FastCtx {
            const float* m_Link;
            float m_Draw[3];
            std::uintptr_t m_Arrow;
            float m_ArrowDist;
        };

        /* Plek van Links trekhand (Weapon_R) in de wereld, na ReadHands ; onbekend : Link zelf. */
        void DrawHand(const float link[12], float out[3]) {
            float hand[12];
            Compose(link, s_HandRel[1], hand);
            for (int i = 0; i < 3; i++)
                out[i] = s_HandOk[1] ? hand[i * 4 + 3] : link[i * 4 + 3];
        }

        bool FastSlot(const coop::game::ActorInfo& info, void* user) {
            auto& ctx = *static_cast<FastCtx*>(user);
            const float* link = ctx.m_Link;
            if (IsArrowName(info.m_Name)) {
                const float dx = info.m_Pos[0] - ctx.m_Draw[0], dy = info.m_Pos[1] - ctx.m_Draw[1], dz = info.m_Pos[2] - ctx.m_Draw[2];
                const float d = dx * dx + dy * dy + dz * dz;
                if (info.m_HashId == 0 && d < 3.0f * 3.0f && (ctx.m_Arrow == 0 || d < ctx.m_ArrowDist)) {
                    ctx.m_Arrow = info.m_Actor;
                    ctx.m_ArrowDist = d;
                }
                return false;
            }
            for (int k = 0; k < Slots; k++) {
                if (s_SlotActor[k] != info.m_Actor || s_Sent[k].m_Crc == 0 || std::strcmp(info.m_Name, s_SentNames[k]) != 0)
                    continue;
                float m[12];
                coop::game::GetActorMtx(info.m_Actor, m);
                Pose p;
                p.m_Crc = s_Sent[k].m_Crc;
                p.m_Fire = s_Sent[k].m_Fire; /* van de laatste volledige meting */
                Relative(link, m, p.m_Rel);
                const float x = p.m_Rel[3], y = p.m_Rel[7], z = p.m_Rel[11];
                const bool slate = k == SlateSlot;
                const float reach = slate ? SlateReach : MaxFlat;
                if (y >= (slate ? SlateMin : -0.2f) && y <= (slate ? SlateMax : MaxHeight) && x * x + z * z <= reach * reach) {
                    p.m_Hand = slate ? SlateSpot(p) : HandOf(k, p, info.m_Name);
                    g_Local[k].Write(p);
                    if (p.m_Hand != 0 && coop::flame_rules::IsTorch(info.m_Name))
                        SwingTorch(info.m_Actor, info.m_Name, p.m_Rel, m);
                }
            }
            return false;
        }

        void FastSample() {
            coop::game::PlayerState st;
            if (!g_LocalFast.load(std::memory_order_relaxed) || !coop::game::IsWorldReady() || !coop::game::ReadPlayer(st)
                || st.m_PlayerActor == 0)
                return;
            float link[12];
            coop::game::GetActorMtx(st.m_PlayerActor, link);
            ReadHands(st.m_PlayerActor);
            FastCtx ctx {};
            ctx.m_Link = link;
            DrawHand(link, ctx.m_Draw);
            coop::game::ForEachNamedActor(IsCarried, FastSlot, &ctx);
            if (!Aiming() || ctx.m_Arrow == 0 || !TakeArrow(ctx.m_Arrow, coop::game::GetActorName(ctx.m_Arrow), link))
                DropArrow(); /* geschoten of weggestopt */
        }

    }

    bool ShareFromWorld(std::uintptr_t actor) {
        const char* name = coop::game::GetActorName(actor);
        if (!coop::session::g_Remote.IsActive() || DropTracked(actor) || IsPartnerDropCopy(actor, name))
            return false;
        LetGo* slot = nullptr;
        for (LetGo& lg : s_LetGo) {
            if (lg.m_Actor == actor)
                return false;
            if (lg.m_Actor == 0 && slot == nullptr)
                slot = &lg;
        }
        if (slot == nullptr)
            return false;
        *slot = LetGo {};
        slot->m_Actor = actor;
        std::snprintf(slot->m_Name, sizeof(slot->m_Name), "%s", name);
        return true;
    }

    void NoteKill(const float pos[3], bool ownLoot) {
        Kill& k = s_Kills[s_NextKill++ % (sizeof(s_Kills) / sizeof(s_Kills[0]))];
        std::memcpy(k.m_Pos, pos, sizeof(k.m_Pos));
        k.m_Scan = s_DropScans + 1;
        k.m_OwnLoot = ownLoot;
    }

    void OnFrameLocal() {
        UpdateFast();
        /* Chargement (partie rechargee, sanctuaire, Game Over) : les objets suivis disparaissent sans etre detruits
           chez l'autre ; on les oublie sans rien annoncer. Essai gd9 : apres un rechargement, le Link garde la meme
           adresse et la copie disparue etait annoncee « detruite », ce qui retirait l'original chez l'autre. */
        if (!coop::game::IsWorldReady()) {
            int n = 0;
            for (Drop& d : s_Drops)
                if (d.m_Actor != 0 || d.m_Pending) {
                    n++;
                    d = Drop {};
                }
            for (Kill& k : s_Kills)
                k = Kill {};
            /* Historique des ramassages aussi : apres un rechargement, l'inventaire est revenu en arriere ;
               une annonce de l'autre ne doit plus rien retirer (relecture Codex). */
            for (Picked& p : s_Picked)
                p = Picked {};
            if (n > 0)
                Logging.Log("[botw-coop] object op de grond : laden, %d gedeeld(e) object(en) zonder aankondiging vergeten", n);
        }
        ApplyIncomingGifts();
#ifdef COOP_TEST_REMOVE_EQUIPPED
        {
            static int s_Seen = 0;
            const int n = g_TestRemoveEquipped.load(std::memory_order_acquire);
            if (n != s_Seen && coop::game::IsWorldReady()) {
                s_Seen = n;
                coop::game::DebugRemoveEquippedWeapon();
            }
        }
#endif
        if (++s_LocalFrames % ScanEvery != 0) {
            FastSample();
            return;
        }
        coop::game::PlayerState st;
        if (!coop::game::IsWorldReady() || !coop::game::ReadPlayer(st) || st.m_PlayerActor == 0)
            return;
        float link[12];
        coop::game::GetActorMtx(st.m_PlayerActor, link);

        /* Nouveau Link (sauvegarde rechargee, Game Over) : les objets suivis ont disparu sans etre detruits chez
           l'autre ; on les oublie sans rien annoncer (relecture Codex : sinon « detruit » retirait sa copie). */
        static std::uintptr_t s_DropPlayer = 0;
        if (st.m_PlayerActor != s_DropPlayer) {
            if (s_DropPlayer != 0) {
                int n = 0;
                for (Drop& d : s_Drops)
                    if (d.m_Actor != 0 || d.m_Pending) {
                        n++;
                        d = Drop {};
                    }
                if (n > 0)
                    Logging.Log("[botw-coop] object op de grond : wereld herladen, %d gedeeld(e) object(en) zonder aankondiging vergeten", n);
            }
            s_DropPlayer = st.m_PlayerActor;
        }

        RefreshPouch(false);
        RefreshMaterialNames();
        LogArrowCounts(st.m_PlayerActor);

        NearCtx near {};
        std::memcpy(near.m_Pos, st.m_Pos, sizeof(near.m_Pos));
        ReadHands(st.m_PlayerActor);
        DrawHand(link, near.m_Draw);
        coop::game::ForEachNamedActor(IsCarried, CollectNear, &near);

        /* Op een voertuig, zwevend of op het schild ligt Links oorsprong op heuphoogte of staat hij op het schild
           (gemeten in de clips Horse_Wait en Shield_Board_Go2, 21-12-2026) : de gewone ondergrens liet het schild vallen. */
        const std::uint8_t pose = coop::anim_state::Local();
        const bool lowGear = pose == coop::anim_state::Surf || pose == coop::anim_state::Glide || pose == coop::anim_state::Horse
            || pose == coop::anim_state::Bike || pose == coop::anim_state::Wheelie;
        const float minHeight = lowGear ? -0.2f : MinHeight;

        /* Sheikah Slate : vaste plek, buiten de regels voor laten vallen en doorgeven. */
        Pose slate;
        if (near.m_Slate != 0) {
            float m[12];
            coop::game::GetActorMtx(near.m_Slate, m);
            Relative(link, m, slate.m_Rel);
            const float x = slate.m_Rel[3], y = slate.m_Rel[7], z = slate.m_Rel[11];
            if (y >= SlateMin && y <= SlateMax && x * x + z * z <= SlateReach * SlateReach)
                slate.m_Crc = Crc32(SlateActor);
        }
        if (slate.m_Crc != s_Sent[SlateSlot].m_Crc && s_LocalLogs++ < 40)
            Logging.Log("[botw-coop] wapens : Sheikah Slate %s", slate.m_Crc != 0 ? "bij Link" : "niet te zien");
        s_Sent[SlateSlot] = slate;
        s_SlotActor[SlateSlot] = slate.m_Crc != 0 ? near.m_Slate : 0;
        std::strncpy(s_SentNames[SlateSlot], slate.m_Crc != 0 ? SlateActor : "", sizeof(s_SentNames[0]) - 1);
        slate.m_Hand = SlateSpot(slate);
        g_Local[SlateSlot].Write(slate);
#if defined(COOP_TEST_SPAWN)
        g_Remote[SlateSlot].Write(slate);
#endif

        if (!Aiming() || near.m_Arrow == 0 || !TakeArrow(near.m_Arrow, coop::game::GetActorName(near.m_Arrow), link))
            DropArrow();
        else {
            /* Pijl in het vuur van de partner, en zijn eigen vuur voor de ander. */
            const std::uint8_t fire = FireOf(near.m_Arrow, s_SentNames[ArrowSlot]);
            if (fire != s_Sent[ArrowSlot].m_Fire) {
                s_Sent[ArrowSlot].m_Fire = fire;
                g_Local[ArrowSlot].Write(s_Sent[ArrowSlot]);
            }
            WarmHeld(near.m_Arrow, s_SentNames[ArrowSlot]);
        }

        Pose found[WornSlots];
        char names[WornSlots][48] = {};
        std::uintptr_t actors[WornSlots] = {};
        int n = 0;
        for (int i = 0; i < near.m_Count && n < WornSlots; i++) {
            if (IsPartnerDropCopy(near.m_Actors[i], coop::game::GetActorName(near.m_Actors[i])))
                continue;
            float m[12];
            coop::game::GetActorMtx(near.m_Actors[i], m);
            Pose p;
            Relative(link, m, p.m_Rel);
            const float x = p.m_Rel[3], y = p.m_Rel[7], z = p.m_Rel[11];
            if (y < minHeight || y > MaxHeight || x * x + z * z > MaxFlat * MaxFlat) {
                /* Lachee depuis le menu, l'arme peut tomber entre deux releves sans jamais etre vue
                   portee (essai bw3 : arc pose a 2,3 m du partenaire, aucun don). Une arme au sol a
                   moins de 3 m dont l'inventaire vient de perdre un exemplaire est donc surveillee aussi. */
                const char* ground = coop::game::GetActorName(near.m_Actors[i]);
                if (RecentlyRemoved(ground)) {
                    bool known = false;
                    for (const LetGo& lg : s_LetGo)
                        known |= lg.m_Actor == near.m_Actors[i];
                    for (LetGo& lg : s_LetGo)
                        if (!known && lg.m_Actor == 0) {
                            lg = LetGo {};
                            lg.m_Actor = near.m_Actors[i];
                            std::strncpy(lg.m_Name, ground, sizeof(lg.m_Name) - 1);
                            lg.m_FromPouch = TakeRemoved(lg.m_Name, lg.m_Bonus);
                            if (s_GiftLogs++ < 20)
                                Logging.Log("[botw-coop] gift : %s op de grond bij Link, uit de inventaris, 10 s bewaakt (bonus %x/%d)",
                                    lg.m_Name, lg.m_Bonus.m_Flags, lg.m_Bonus.m_Value);
                            break;
                        }
                }
                continue; /* pas porte : au sol, lance, ou ailleurs */
            }
            const char* name = coop::game::GetActorName(near.m_Actors[i]);
#if defined(COOP_TEST_WPN_AS)
            /* Essai (jamais dans la build a jouer) : le bras de Bokoblin porte est annonce au partenaire comme
               bras de Lezalfos (1) ou de Moblin (2), meme pose : verifie leur copie sans passer par le menu. */
            if (std::strcmp(name, "Weapon_Sword_019") == 0)
                name = COOP_TEST_WPN_AS == 1 ? "Weapon_Sword_020" : "Weapon_Lsword_019";
#endif
            p.m_Crc = Crc32(name);
            p.m_Fire = FireOf(near.m_Actors[i], name);
            for (int hand = 0; hand < 2; hand++) { /* alleen wat hij vasthoudt, niet wat op zijn rug hangt */
                const float dx = x - s_HandRel[hand][3], dy = y - s_HandRel[hand][7], dz = z - s_HandRel[hand][11];
                if (s_HandOk[hand] && dx * dx + dy * dy + dz * dz < HandNear * HandNear * 4.0f) {
                    WarmHeld(near.m_Actors[i], name);
                    break;
                }
            }
            found[n] = p;
            std::strncpy(names[n], name, sizeof(names[n]) - 1);
            actors[n] = near.m_Actors[i];
            n++;
        }

        /* Dons : une arme portee au releve precedent qui ne l'est plus est surveillee (HandleLetGo). */
        for (int k = 0; k < s_PrevWornCount; k++) {
            bool still = false;
            for (int i = 0; i < n; i++)
                still |= actors[i] == s_PrevWorn[k].m_Actor;
            if (still || std::strncmp(s_PrevWorn[k].m_Name, "Weapon_Sheath", 13) == 0)
                continue;
            bool known = false;
            for (const LetGo& lg : s_LetGo)
                known |= lg.m_Actor == s_PrevWorn[k].m_Actor;
            for (LetGo& lg : s_LetGo)
                if (!known && lg.m_Actor == 0) {
                    lg.m_Actor = s_PrevWorn[k].m_Actor;
                    std::memcpy(lg.m_Name, s_PrevWorn[k].m_Name, sizeof(lg.m_Name));
                    lg.m_Scans = 0;
                    lg.m_Bonus = {};
                    lg.m_FromPouch = TakeRemoved(lg.m_Name, lg.m_Bonus);
                    if (s_GiftLogs++ < 20)
                        Logging.Log("[botw-coop] gift : %s heeft Link verlaten, 10 s bewaakt (bonus %x/%d)", lg.m_Name,
                            lg.m_Bonus.m_Flags, lg.m_Bonus.m_Value);
                    break;
                }
        }
        s_PrevWornCount = n;
        for (int i = 0; i < n; i++) {
            s_PrevWorn[i].m_Actor = actors[i];
            std::memcpy(s_PrevWorn[i].m_Name, names[i], sizeof(s_PrevWorn[i].m_Name));
        }

        /* Materiaux tenus dans les mains, puis poses : surveilles comme les armes lachees. */
        std::uintptr_t held[MaxHeld] = {};
        char heldName[MaxHeld][48] = {};
        int h = 0;
        for (int i = 0; i < near.m_ItemCount && h < MaxHeld; i++) {
            float m[12], rel[12];
            coop::game::GetActorMtx(near.m_Items[i], m);
            Relative(link, m, rel);
            if (!IsWornRel(rel))
                continue;
            const char* itemName = coop::game::GetActorName(near.m_Items[i]);
            if (!IsPouchMaterial(itemName))
                continue; /* jamais vu dans l'inventaire : pas un objet tenu */
            held[h] = near.m_Items[i];
            std::strncpy(heldName[h], itemName, sizeof(heldName[h]) - 1);
            bool before = false;
            for (int k = 0; k < s_PrevHeldCount; k++)
                before |= s_PrevHeld[k] == held[h];
            if (!before && s_GiftLogs++ < 20)
                Logging.Log("[botw-coop] gift : %s vastgehouden door Link (%.2f m boven zijn voeten)", heldName[h], static_cast<double>(rel[7]));
            h++;
        }
        for (int k = 0; k < s_PrevHeldCount; k++) {
            bool still = false;
            for (int i = 0; i < h; i++)
                still |= held[i] == s_PrevHeld[k];
            bool known = false;
            for (const LetGo& lg : s_LetGo)
                known |= lg.m_Actor == s_PrevHeld[k];
            if (still || known)
                continue;
            for (LetGo& lg : s_LetGo)
                if (lg.m_Actor == 0) {
                    lg = LetGo {};
                    lg.m_Actor = s_PrevHeld[k];
                    std::memcpy(lg.m_Name, s_PrevHeldName[k], sizeof(lg.m_Name));
                    if (s_GiftLogs++ < 20)
                        Logging.Log("[botw-coop] gift : %s neergelegd of gegooid, 10 s bewaakt", lg.m_Name);
                    break;
                }
        }
        ShareHeld(held, heldName, h, link);
        s_PrevHeldCount = h;
        for (int i = 0; i < h; i++) {
            s_PrevHeld[i] = held[i];
            std::memcpy(s_PrevHeldName[i], heldName[i], sizeof(s_PrevHeldName[i]));
        }

        WatchLoot(link);
        HandleLetGo(link);
        UpdateDrops(link);

        int before = 0;
        for (int k = 0; k < WornSlots; k++)
            before += s_Sent[k].m_Crc != 0;
        /* Moins d'objets qu'avant : doit tenir 5 releves (0,5 s ; chargement, objet qui passe hors zone). */
        if (n < before && ++s_FewerScans < 5)
            return;
        s_FewerScans = 0;

        /* Emplacements stables : un objet garde le sien, les nouveaux prennent les libres. */
        Pose next[WornSlots];
        char nextNames[WornSlots][48] = {};
        std::uintptr_t nextActor[WornSlots] = {};
        bool used[WornSlots] = {};
        bool placed[WornSlots] = {};
        for (int i = 0; i < n; i++)
            for (int k = 0; k < WornSlots; k++)
                if (!used[k] && s_Sent[k].m_Crc == found[i].m_Crc) {
                    next[k] = found[i];
                    std::memcpy(nextNames[k], names[i], sizeof(nextNames[k]));
                    nextActor[k] = actors[i];
                    used[k] = placed[i] = true;
                    break;
                }
        for (int i = 0; i < n; i++) {
            if (placed[i])
                continue;
            for (int k = 0; k < WornSlots; k++)
                if (!used[k] && s_Sent[k].m_Crc == 0) {
                    next[k] = found[i];
                    std::memcpy(nextNames[k], names[i], sizeof(nextNames[k]));
                    nextActor[k] = actors[i];
                    used[k] = placed[i] = true;
                    break;
                }
            for (int k = 0; k < WornSlots && !placed[i]; k++)
                if (!used[k]) {
                    next[k] = found[i];
                    std::memcpy(nextNames[k], names[i], sizeof(nextNames[k]));
                    nextActor[k] = actors[i];
                    used[k] = placed[i] = true;
                }
        }

        bool changed = false;
        for (int k = 0; k < WornSlots; k++) {
            changed |= next[k].m_Crc != s_Sent[k].m_Crc;
            if (next[k].m_Fire != s_Sent[k].m_Fire && s_FireLogs++ < 60)
                Logging.Log("[botw-coop] vuur : plek %d %s %s", k, nextNames[k],
                    next[k].m_Fire == 0 ? "brandt niet meer" : next[k].m_Fire == 1 ? "brandt" : "brandt blauw");
            s_Sent[k] = next[k];
            s_SlotActor[k] = nextActor[k];
            std::memcpy(s_SentNames[k], nextNames[k], sizeof(s_SentNames[k]));
            next[k].m_Hand = HandOf(k, next[k], nextNames[k]);
            g_Local[k].Write(next[k]);
#if defined(COOP_TEST_SPAWN)
            /* Essai sans partenaire : le pantin de test porte les objets du joueur local. */
            g_Remote[k].Write(next[k]);
#endif
        }
        if (changed && s_LocalLogs++ < 40) {
            int count = 0;
            for (int k = 0; k < WornSlots; k++)
                if (s_Sent[k].m_Crc != 0) {
                    count++;
                    Logging.Log("[botw-coop] wapens : plek %d = %s (%08x), positie in het referentiekader van Link (%.2f, %.2f, %.2f)", k,
                        s_SentNames[k], s_Sent[k].m_Crc, static_cast<double>(s_Sent[k].m_Rel[3]),
                        static_cast<double>(s_Sent[k].m_Rel[7]), static_cast<double>(s_Sent[k].m_Rel[11]));
                }
            if (count == 0)
                Logging.Log("[botw-coop] wapens : geen enkel object meer gedragen");
        }
    }

    namespace {
        /* Een aangevraagd wapen waarvan de plek intussen iets anders kreeg, verschijnt later alsnog en bleef dan los in de
           wereld hangen (proef 22-12-2026 : een zwevende boog naast de partner). Twee rondes na elkaar van niemand : weg. */
        struct OrphanCtx {
            std::uintptr_t m_Actors[4];
            int m_Count;
        };

        /* Van deze pop, of wacht een plek er nog op (pops.hpp) ? */
        bool Claims(std::uintptr_t actor, const char* name) {
            for (const Shown& sh : s_Shown)
                if (sh.m_Actor == actor
                    || (name != nullptr && sh.m_Actor == 0 && sh.m_Name != nullptr && std::strcmp(sh.m_Name, name) == 0))
                    return true;
            return false;
        }

        /* Zelfde wapen bij een andere pop : zoek er een van niemand. */
        struct FreeCtx {
            const char* m_Name;
            const float* m_Pos;
            std::uintptr_t m_Actor;
        };
        bool CollectFree(const coop::game::ActorInfo& info, void* user) {
            auto& ctx = *static_cast<FreeCtx*>(user);
            const float dx = info.m_Pos[0] - ctx.m_Pos[0], dy = info.m_Pos[1] - ctx.m_Pos[1], dz = info.m_Pos[2] - ctx.m_Pos[2];
            if (info.m_Name == nullptr || std::strcmp(info.m_Name, ctx.m_Name) != 0 || dx * dx + dy * dy + dz * dz > 64.0f
                || coop::pops::Claimed(info.m_Actor, nullptr) || coop::game::GetActorState(info.m_Actor) == 3)
                return false;
            ctx.m_Actor = info.m_Actor;
            return true;
        }

        bool CollectOrphan(const coop::game::ActorInfo& info, void* user) {
            auto& ctx = *static_cast<OrphanCtx*>(user);
            if (info.m_Name == nullptr || std::strncmp(info.m_Name, "CoopWeapon_", 11) != 0)
                return false;
            if (coop::pops::Claimed(info.m_Actor, info.m_Name))
                return false;
            if (coop::game::GetActorState(info.m_Actor) != 3)
                ctx.m_Actors[ctx.m_Count++] = info.m_Actor;
            return ctx.m_Count >= 4;
        }

        void RemoveOrphans() {
            static OrphanCtx s_Before {};
            static int s_Logs = 0;
            if (s_Frames % 30 != 0)
                return;
            OrphanCtx now {};
            coop::game::ForEachNamedActor([](const char* name) { return std::strncmp(name, "CoopWeapon_", 11) == 0; }, CollectOrphan, &now);
            for (int i = 0; i < now.m_Count; i++)
                for (int o = 0; o < s_Before.m_Count; o++)
                    if (now.m_Actors[i] == s_Before.m_Actors[o]) {
                        coop::game::DeleteActor(now.m_Actors[i]);
                        if (s_Logs++ < 20)
                            Logging.Log("[botw-coop] wapens van de partner : los voorwerp van een oude aanvraag opgeruimd");
                        break;
                    }
            s_Before = now;
        }
    }

    void OnFramePuppet(std::uintptr_t puppet, const float puppetMtx[12]) {
        static coop::game::Bone s_PuppetHand[Spots];
        s_Frames++;
        coop::pops::g_Claims[COOP_POP - 1] = Claims;
        coop::pops::g_Flames[COOP_POP - 1] = FlameAt;
        RemoveOrphans();
        bool listed[Slots];
        RefreshListed(listed);
        const float pos[3] = { puppetMtx[3], puppetMtx[7], puppetMtx[11] };
        bool requestedThisFrame = false;

        for (int s = 0; s < Slots; s++) {
            Shown& sh = s_Shown[s];
            if (sh.m_Actor != 0 && !listed[s]) {
                Logging.Log("[botw-coop] wapens van de partner : object %d (%s) vernietigd door het spel, wordt opnieuw gemaakt", s, sh.m_Name);
                sh.m_Actor = 0;
                sh.m_Glow = {};
                sh.m_GlowName = nullptr;
                sh.m_GlowAt = 0;
                sh.m_State = SlotState::Idle;
            }

            Pose want = g_Remote[s].Read();
            /* Pijl en Slate : opnieuw maken kost een halve seconde en soms zeven, dus blijven ze een halve minuut onzichtbaar klein bestaan. */
            bool hidden = false;
            if (s == ArrowSlot || s == SlateSlot) {
                std::uint64_t& seen = s == ArrowSlot ? s_ArrowFrame : s_SlateSeen;
                if (want.m_Crc != 0)
                    seen = s_Frames;
                else if (sh.m_Crc != 0 && s_Frames - seen < 900) {
                    hidden = true;
                    want.m_Crc = sh.m_Crc;
                }
            }
            if (want.m_Crc != sh.m_Crc) {
                if (sh.m_Actor != 0) {
                    coop::champion_fx::Fade(sh.m_Glow);
                    coop::game::DeleteActor(sh.m_Actor);
                    Logging.Log("[botw-coop] wapens van de partner : object %d (%s) verwijderd", s, sh.m_Name);
                }
                sh = Shown {};
                sh.m_Crc = want.m_Crc;
                sh.m_Name = want.m_Crc != 0 ? coop::config::WeaponActorFor(want.m_Crc) : nullptr;
                sh.m_State = sh.m_Name != nullptr ? SlotState::Idle : SlotState::None;
                if (want.m_Crc != 0 && sh.m_Name == nullptr && s_RemoteLogs++ < 20)
                    Logging.Log("[botw-coop] wapens van de partner : object %d onbekend (%08x), niet getoond", s, want.m_Crc);
            }

            switch (sh.m_State) {
                case SlotState::None:
                case SlotState::GaveUp:
                    break;

                case SlotState::Idle:
                    if (requestedThisFrame)
                        break;
                    if (coop::game::RequestCreateActorAwake(sh.m_Name, pos)) {
                        requestedThisFrame = true;
                        sh.m_State = SlotState::Requested;
                        sh.m_Since = s_Frames;
                        std::memcpy(sh.m_RequestPos, pos, sizeof(pos));
                    } else {
                        sh.m_State = SlotState::GaveUp;
                        Logging.Log("[botw-coop] wapens van de partner : het spel weigert \"%s\" aan te maken", sh.m_Name);
                    }
                    break;

                case SlotState::Requested: {
                    if ((s_Frames - sh.m_Since) % 5 != 0)
                        break;
                    std::uintptr_t actor = coop::game::FindActor(sh.m_Name, sh.m_RequestPos, 8.0f);
                    for (int o = 0; o < Slots; o++)
                        if (o != s && actor != 0 && s_Shown[o].m_Actor == actor)
                            actor = 0;
                    if (actor != 0 && coop::pops::Claimed(actor, nullptr)) {
                        FreeCtx other { sh.m_Name, sh.m_RequestPos, 0 };
                        coop::game::ForEachListedActor(CollectFree, &other);
                        actor = other.m_Actor;
                    }
                    if (actor != 0) {
                        sh.m_Actor = actor;
                        sh.m_Sequence = nullptr;
                        sh.m_State = SlotState::Alive;
                        Logging.Log("[botw-coop] wapens van de partner : \"%s\" GEMAAKT na %lu frames (object %d)",
                            sh.m_Name, s_Frames - sh.m_Since, s);
                    } else if (s_Frames - sh.m_Since > 600) {
                        sh.m_Failures++;
                        sh.m_State = sh.m_Failures >= 3 ? SlotState::GaveUp : SlotState::Failed;
                        sh.m_Since = s_Frames;
                        Logging.Log("[botw-coop] wapens van de partner : \"%s\" niet gevonden (mislukking %d/3)", sh.m_Name, sh.m_Failures);
                    }
                    break;
                }

                case SlotState::Failed:
                    if (s_Frames - sh.m_Since > 300)
                        sh.m_State = SlotState::Idle;
                    break;

                case SlotState::Alive: {
                    float world[12];
                    if (hidden) {
                        std::memcpy(world, puppetMtx, sizeof(world));
                        for (int i = 0; i < 12; i++)
                            world[i] = i % 4 == 3 ? puppetMtx[i] + puppetMtx[i - 2] : puppetMtx[i] * 0.001f;
                    } else {
                        float held[12];
                        const int h = want.m_Hand - 1;
                        if (h >= 0 && coop::game::ReadBone(puppet, HandBones[h], s_PuppetHand[h], held)) {
                            if (h == Hip) {
                                float hung[12];
                                Compose(held, HipGrip, hung);
                                std::memcpy(held, hung, sizeof(held));
                            }
                            Compose(puppetMtx, held, world);
#if COOP_POP == 1
                            if (h == 1)
                                coop::sword_probe::OnFrame(puppet, puppetMtx, sh.m_Actor, held, world);
#endif
                            static bool s_Said = false;
                            if (!s_Said) {
                                s_Said = true;
                                Logging.Log("[botw-coop] wapens van de partner : %s hangt in zijn %s (%.2f, %.2f, %.2f)", sh.m_Name,
                                    h == 0 ? "linkerhand" : h == Hip ? "riem" : "rechterhand", static_cast<double>(held[3]), static_cast<double>(held[7]), static_cast<double>(held[11]));
                            }
                        } else
                            Compose(puppetMtx, want.m_Rel, world);
                    }
                    if (std::strncmp(sh.m_Name, "CoopWeapon_Weapon_Bow_", 22) == 0) {
                        const char* const sequence = BowSequence();
                        if (sh.m_Sequence == nullptr || std::strcmp(sh.m_Sequence, sequence) != 0) {
                            sh.m_Sequence = sequence;
                            coop::game::PlayActorSequence(sh.m_Actor, sequence);
                        }
                    }
                    coop::game::SetActorMtx(sh.m_Actor, world);
                    /* Vlam : naam en plek komen uit de effecten van het echte wapen (ELink, build_puppet.py). */
                    const std::uint8_t fire = hidden || coop::clock::NowMs() - g_RemoteFireAt[s].load(std::memory_order_relaxed) > FireNewsMs
                        ? 0 : want.m_Fire;
                    s_Flames[s].m_Fire = fire;
                    if (fire != 0) {
                        s_Flames[s].m_Shape = coop::flame_rules::Place(coop::flame_rules::ShapeOf(sh.m_Name), world);
                        s_Flames[s].m_AtMs = coop::clock::NowMs();
                    }
                    UpdateGlow(sh, fire == 1 ? "Chemical_Fire" : fire == 2 ? "Chemical_BlueFire"
                        : s == ArrowSlot && !hidden ? ArrowGlow(sh.m_Name) : nullptr);
                    if (s == SlateSlot && !hidden) {
                        std::memcpy(s_SlateMtx, world, sizeof(world));
                        s_SlateFrame = s_Frames;
                    }
                    break;
                }
            }
        }
    }

    int BowsOnLink(WornBow (&out)[2]) {
        int count = 0;
        for (int k = 0; k < WornSlots && count < 2; k++)
            if (s_Sent[k].m_Crc != 0 && std::strncmp(s_SentNames[k], "Weapon_Bow_", 11) == 0)
                out[count++] = { s_SentNames[k], s_SlotActor[k] };
        return count;
    }

    const char* NockedArrow() { return s_Sent[ArrowSlot].m_Crc != 0 ? s_SentNames[ArrowSlot] : nullptr; }

    bool PuppetSlate(float out[12]) {
        if (s_SlateFrame == 0 || s_SlateFrame != s_Frames)
            return false;
        std::memcpy(out, s_SlateMtx, sizeof(s_SlateMtx));
        return true;
    }

    bool RemoteBoardUp(float up[3]) {
        for (int s = 0; s < Slots; s++) {
            const Pose p = g_Remote[s].Read();
            const char* name = p.m_Crc != 0 ? coop::config::WeaponActorFor(p.m_Crc) : nullptr;
            const float x = p.m_Rel[3], y = p.m_Rel[7], z = p.m_Rel[11];
            if (name == nullptr || std::strstr(name, "Shield") == nullptr || y < -0.25f || y > 0.35f || x * x + z * z > 0.5f * 0.5f)
                continue;
            /* De as van het schild die het meest omhoog of omlaag wijst staat loodrecht op de plank. */
            int axis = 0;
            for (int c = 1; c < 3; c++)
                if (std::fabs(p.m_Rel[4 + c]) > std::fabs(p.m_Rel[4 + axis]))
                    axis = c;
            const float n[3] = { p.m_Rel[axis], p.m_Rel[4 + axis], p.m_Rel[8 + axis] };
            const float len = std::sqrt(n[0] * n[0] + n[1] * n[1] + n[2] * n[2]);
            if (len < 0.01f)
                continue;
            for (int r = 0; r < 3; r++)
                up[r] = n[r] / (n[1] < 0.0f ? -len : len);
            return true;
        }
        return false;
    }

    bool RemoteBowAt(float pos[3], float dir[3], bool& inHand) {
        for (int s = 0; s < Slots; s++) {
            const Pose p = g_Remote[s].Read();
            const char* name = p.m_Crc != 0 ? coop::config::WeaponActorFor(p.m_Crc) : nullptr;
            if (name == nullptr || std::strstr(name, "Weapon_Bow_") == nullptr)
                continue;
            for (int r = 0; r < 3; r++)
                pos[r] = p.m_Rel[r * 4 + 3], dir[r] = -p.m_Rel[r * 4];
            inHand = p.m_Hand == 1;
            return true;
        }
        return false;
    }

    float FlameAt(const float pos[3]) {
        coop::flame_rules::Shape spot;
        std::memcpy(spot.m_A, pos, sizeof(spot.m_A));
        std::memcpy(spot.m_B, pos, sizeof(spot.m_B));
        const std::uint64_t now = coop::clock::NowMs();
        float nearest = 1e12f;
        for (const Flame& f : s_Flames)
            if (f.m_Fire != 0 && now - f.m_AtMs <= FlameFreshMs)
                nearest = std::min(nearest, coop::flame_rules::Dist2(f.m_Shape, spot));
        return std::sqrt(nearest);
    }

    bool RemoteWeaponBurns() {
        const std::uint64_t now = coop::clock::NowMs();
        for (int s = 0; s < WornSlots; s++) {
            const Pose p = g_Remote[s].Read();
            if (p.m_Crc == 0 || p.m_Fire == 0 || now - g_RemoteFireAt[s].load(std::memory_order_relaxed) > FireNewsMs)
                continue;
            const char* const name = coop::config::WeaponActorFor(p.m_Crc);
            if (name != nullptr && (std::strstr(name, "Weapon_Sword_") != nullptr || std::strstr(name, "Weapon_Lsword_") != nullptr
                                    || std::strstr(name, "Weapon_Spear_") != nullptr))
                return true;
        }
        return false;
    }

    void SetDissolve(float level) {
        bool listed[Slots] = {};
        RefreshListed(listed);
        for (int s = 0; s < Slots; s++)
            if (listed[s])
                coop::warp_look::Dissolve(s_Shown[s].m_Actor, level);
    }

    void RemoveAll(bool deleteActors) {
        bool listed[Slots] = {};
        if (deleteActors)
            RefreshListed(listed);
        for (int s = 0; s < Slots; s++) {
            Shown& sh = s_Shown[s];
            if (sh.m_Actor != 0 && deleteActors && listed[s]) {
                coop::champion_fx::Fade(sh.m_Glow);
                coop::game::DeleteActor(sh.m_Actor);
            }
            if (sh.m_Actor != 0)
                Logging.Log("[botw-coop] wapens van de partner : object %d (%s) %s", s, sh.m_Name,
                    deleteActors && listed[s] ? "weggehaald" : "vergeten");
            sh = Shown {};
        }
    }

}
