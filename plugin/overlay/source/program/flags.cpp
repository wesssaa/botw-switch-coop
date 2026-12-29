#include "flags.hpp"
#include "fountain_rules.hpp"
#include "clock.hpp"
#include "config.hpp"
#include "cutscene.hpp"
#include "cutscene_rules.hpp"
#include "enemy_life.hpp"
#include "trees.hpp"
#include "item_share.hpp"
#include "log_budget.hpp"
#include "korok_reset.hpp"
#include "korok_wait.hpp"
#include "moon_sync.hpp"
#include "notify.hpp"
#include "objects.hpp"
#include "net_probe.hpp"
#include "quest_share.hpp"
#include "relic_news.hpp"
#include "relic_steps.hpp"
#include "saves.hpp"
#include "session.hpp"

#include "game.hpp"

#include "lib.hpp"
#include <lib/log/logger_mgr.hpp>
#include <lib/util/sys/modules.hpp>

#include <algorithm>
#include <cmath>
#include <cstring>
#include <iterator>

namespace coop::flags {

    namespace {

        /*
         * ksys::gdt::Manager::sInstance en 1.9.0 : pointeur a main+0x1e3b188.
         * Trouve ainsi (tools/analysis/xref.py sur notre dump) : la chaine
         * "GameDataHeap" n'est referencee que par Manager::init (main+0x112b150),
         * appelee une seule fois (main+0x127e88c) avec x0 = *[*[main+0x1d66478]] ;
         * l'entree de table a main+0x1d66478 contient l'adresse main+0x1e3b188.
         */
        constexpr std::uintptr_t ManagerInstancePtr = 0x1e3b188;
        /* TriggerParam::setBool(value, index, check_permissions, bypass_one_trigger_check), BOTW 1.9.0. */
        constexpr std::uintptr_t TriggerParamSetBool = 0x1138814;
        /* TriggerParam::setS32, appele par gdt::Manager::setS32 (0x6b6b3c -> 0x6b7710). */
        constexpr std::uintptr_t TriggerParamSetS32 = 0x1138e00;
        constexpr std::uintptr_t TriggerParamGetS32Idx = 0x1143958;

        /* sead::PtrArray : nombre (s32), capacite (s32), tableau de pointeurs. */
        struct PtrArray {
            std::int32_t   m_Num;
            std::int32_t   m_Max;
            std::uintptr_t m_Buffer;
        };

        /* TriggerParam (gdtTriggerParam.h) : mResourceFlags (u32) puis les tableaux. */
        constexpr std::size_t Param_BoolFlags = 0x08;
        constexpr std::size_t Param_S32Flags  = 0x18;

        template<typename T>
        bool Read(std::uintptr_t addr, T& out) {
            if (!coop::game::CanReadMemory(addr, sizeof(T)))
                return false;
            std::memcpy(&out, reinterpret_cast<const void*>(addr), sizeof(T));
            return true;
        }

        bool InMain(std::uintptr_t p) {
            const auto& info = exl::util::GetMainModuleInfo();
            return p >= info.m_Total.m_Start && p < info.m_Total.m_Start + info.m_Total.m_Size;
        }

        std::uintptr_t s_Param = 0;      /* TriggerParam* (tampon principal) */
        std::uintptr_t s_ParamOther = 0; /* l'autre TriggerParam* du Manager (mFlagBuffer1) */
        std::size_t s_ValueOffset = 0;   /* decalage de la valeur dans un drapeau booleen */
        std::size_t s_HashOffset = 0;    /* decalage du hachage du nom */
        bool s_LayoutKnown = false;
        std::uint64_t s_Frames = 0;

        constexpr int MaxBools = 65536;
        std::uint8_t s_LastBool[MaxBools];
        int s_NumBools = 0;
        bool s_HaveSnapshot = false;

        /* Drapeaux vus passer de 1 a 0 pendant la session : etats qui basculent, jamais partages. */
        std::uint8_t s_Toggles[MaxBools];
        int s_ResyncCursor = -1;
        bool s_WasInGame = false;
        /* ReadProgress : pas even na het laden, daarna na elke ronde. */
        constexpr int ProgressAfter = 10; /* beelden */
        int s_ProgressFrames = 0;
        world_rules::Progress s_Progress;
        /* Relecture etalee : prochain indice a relire, changements vus dans la passe en cours. */
        int s_ScanPos = 0;
        int s_PassChanged = 0;
        std::uint64_t s_Sent = 0, s_Applied = 0, s_Dropped = 0;

        /* Le téléchargement natif donne l'application sur la tablette de chaque joueur. */
        struct BeastMap {
            const char* m_Scene;
            std::uint32_t m_DownloadTerminal;
            std::uint32_t m_App;
            std::uint32_t m_Cleared;
        };
        constexpr BeastMap BeastMaps[] = {
            { "MainFieldDungeon/RemainsWind", Crc32("MainFieldDungeon_FldObj_DownloadTerminal_A_01_2498109624"),
                Crc32("IsGet_App_WindRelic"), Crc32("Clear_RemainsWind") },
            { "MainFieldDungeon/RemainsWater", Crc32("MainFieldDungeon_FldObj_DownloadTerminal_A_01_3732591143"),
                Crc32("IsGet_App_WaterRelic"), Crc32("Clear_RemainsWater") },
            { "MainFieldDungeon/RemainsFire", Crc32("MainFieldDungeon_FldObj_DownloadTerminal_A_01_3698093779"),
                Crc32("IsGet_App_FireRelic"), Crc32("Clear_RemainsFire") },
            { "MainFieldDungeon/RemainsElectric", Crc32("MainFieldDungeon_FldObj_DownloadTerminal_A_01_951123958"),
                Crc32("IsGet_App_ElectricRelic"), Crc32("Clear_RemainsElectric") },
        };

        /*
         * Liberation recue pendant que le joueur local est encore dans la meme Creature (essai mdh13) : appliquee
         * des qu'il en sort. Sinon son unite centrale passe a l'etat libere et il ne peut plus faire lui-meme
         * l'activation finale (scene du Prodige, sortie de la Creature) ; la competence arrivait par GiveReward.
         */
        std::uint32_t s_HeldClear[std::size(BeastMaps)] = {};

        int ClearedBeastIndex(std::uint32_t hash) {
            for (int i = 0; i < static_cast<int>(std::size(BeastMaps)); i++)
                if (BeastMaps[i].m_Cleared == hash)
                    return i;
            return -1;
        }

        /* Chaque Fléau a le même placement dans les deux variantes de sa carte. */
        struct BeastBoss {
            const char* m_Scene;
            std::uint32_t m_Placement;
            std::uint32_t m_Removal;
        };
        constexpr BeastBoss BeastBosses[] = {
            { "MainFieldDungeon/RemainsWind", 0xa005bd2a, Crc32("MainFieldDungeon_Enemy_SiteBoss_Bow_2684730666") },
            { "MainFieldDungeon/RemainsWater", 0x2e950876, Crc32("MainFieldDungeon_Enemy_SiteBoss_Spear_781518966") },
            { "MainFieldDungeon/RemainsFire", 0x2835855b, Crc32("MainFieldDungeon_Enemy_SiteBoss_Lsword_674596187") },
            { "MainFieldDungeon/RemainsElectric", 0xdc8aa82c, Crc32("MainFieldDungeon_Enemy_SiteBoss_Sword_3700074540") },
        };

        /* Drapeaux propres a chaque joueur ou a chaque machine (noms presents dans l'executable). */
        constexpr std::uint32_t s_Private[] = {
            Crc32("IsSaveByAuto"), Crc32("FirstTips"), Crc32("DoSnatchDisplay"),
            Crc32("HasAoCVer1"), Crc32("HasAoCVer2"), Crc32("HasAoCVer3"),
            Crc32("WM_DaytimeFlag"), Crc32("WM_IsMorningA"), Crc32("climateFirst"),
            /* Epee de legende sur son socle (F-2) et ses emplacements du DLC : chacun la retire dans son
               monde ; partage, le drapeau « pris » la faisait disparaitre chez l'autre (NOTES 5.96). Aussi
               exclue de la liste blanche (build_sync_flags.py) ; ici pour une liste plus ancienne. */
            Crc32("MainField_Weapon_Sword_070_2427157272"), Crc32("AocField_Weapon_Sword_070_753456110"),
            Crc32("AocField_Weapon_Sword_070_1103301631"), Crc32("AocField_Weapon_Sword_070_1177494317"),
            Crc32("AocField_Weapon_Sword_070_3293659694"),
            /* De quest ervan is pas klaar als deze speler zijn eigen zwaard trok ; ook uitgesloten in build_sync_flags.py. */
            Crc32("Get_MasterSword_Finish"),
            /* Terminaux de téléchargement supplémentaires du catalogue 1.9.0. */
            Crc32("MainFieldDungeon_FldObj_DownloadTerminal_A_01_853644093"),
            Crc32("MainFieldDungeon_FldObj_DownloadTerminal_A_01_3154640188"),
        };
        /* Objets de carte lies a une quete non partagee (torche et fourneau d'Elimith, articles de
           boutique, ennemis de quete...) : chacun garde son exemplaire. Liste triee generee par
           tools/audit_quest_objects.py, regles dans NOTES (audit des objets de quete). Appliquee aussi
           aux drapeaux recus, ce qui protege les joueurs dont la liste blanche est plus ancienne. */
#include "quest_local_flags.inc"
        /* Een Blupee geeft rupees aan wie hem raakt : ieder houdt de zijne, anders is de ander die rupees kwijt. */
#include "blupee_flags.inc"

        /* Terminaux d'entree (y compris les fins d'epreuve) et de rune du catalogue GameData 1.9.0.
           Ils restent locaux aussi avec une ancienne liste CSF1 qui les classait parmi les objets.
           Le retrait premature prive le destinataire de l'acces au sanctuaire ou de la rune. */
        constexpr std::uint32_t ShrineTerminalFlags[] = {
            0x0110118a, 0x01ffb737, 0x02c6fd11, 0x039d6727, 0x04250e4b, 0x06da9874,
            0x06f2047b, 0x0794d692, 0x07f0f33a, 0x0f8b012d, 0x0f8b47d5, 0x116579f3,
            0x12bfadf3, 0x1650975c, 0x16c8db18, 0x18f513ea, 0x1a2fa3d5, 0x1abfc4e9,
            0x1bb5d727, 0x1f485df7, 0x1f4d8f63, 0x20a5295e, 0x21737b5d, 0x28ecc532,
            0x2c9ef53d, 0x2fec2607, 0x301dd9be, 0x335ef5e2, 0x3450e64c, 0x3509fb06,
            0x3a7dee13, 0x3abc175c, 0x3af7b275, 0x3be7a973, 0x3be967b9, 0x3cd8455a,
            0x410edae4, 0x42a0a993, 0x44186eac, 0x466e4d26, 0x468f0ca7, 0x46dbd6b5,
            0x4ee8298b, 0x52083d0e, 0x5326b4a9, 0x5583452b, 0x55eaa4db, 0x56114d4d,
            0x57373442, 0x57d50ab3, 0x5c550f95, 0x5c78cc98, 0x5ca0a27e, 0x6095fc9d,
            0x62eea7df, 0x6486fcc3, 0x67215a3a, 0x692a756a, 0x6b43263b, 0x707af8c8,
            0x7114c5a2, 0x713cc993, 0x74653c02, 0x74e4b209, 0x7523a352, 0x7909a1dd,
            0x7e74df73, 0x84c2f710, 0x88565ea5, 0x8b8cb961, 0x8e2c2cd6, 0x8e3966e1,
            0x8f30c9e4, 0x9146f13c, 0x91c02c9f, 0x943da9b1, 0x948fdfbd, 0x992e76d4,
            0x9fdf1e18, 0xa064ddf5, 0xa0f0b664, 0xa1920e6c, 0xa38d0ff9, 0xa3e481a5,
            0xa72a0de1, 0xa772c17b, 0xa86b1e0f, 0xac562426, 0xad405e06, 0xad80c977,
            0xae24a0b4, 0xb160be05, 0xb1eb879d, 0xb247f3a7, 0xb6af1ccf, 0xb7e0b14b,
            0xb9047c93, 0xb965676c, 0xbc37d69c, 0xbcf550e6, 0xbd3f07de, 0xbded2202,
            0xbdefecff, 0xc108288a, 0xc11cb014, 0xc17bf254, 0xc186c383, 0xc2859218,
            0xc3681384, 0xc5952796, 0xc674fe77, 0xc6be180e, 0xcc4ccfae, 0xcccafcb7,
            0xcdc9f6c9, 0xce752e2e, 0xd26dc112, 0xd3017a36, 0xd6f5c693, 0xd84ce010,
            0xda7c9b31, 0xdc1e12ab, 0xdc6cdee3, 0xdf6870de, 0xe4caf29e, 0xe7a577a5,
            0xeb674376, 0xec9b279f, 0xee5a8b31, 0xee8044bb, 0xf2693607, 0xf2ca584f,
            0xf2fb97d4, 0xf3bddc99, 0xf3f982bb, 0xf7203ba8, 0xf8dcc8fc, 0xf90179fc,
            0xfaa76f72, 0xfe0d3537,
        };

        constexpr std::uint8_t Prop_Writable = 0x2; /* FlagProperties::PropertyFlag (gdtFlag.h) */
        constexpr std::uint8_t Prop_Save     = 0x4;

        /*
         * Voetstukken en Goddelijke Beesten rechtzetten (speelsessie van 22-12-2026) : de wereld van de vriend had nog
         * vlaggen van een oude partij. Die werden gedeeld, dus het voetstuk op elke toren stond al op "gebruikt" (blauw, niets
         * meer te doen) terwijl de toren zelf dicht was, en alle terminals van de vier Beesten stonden al aan.
         * Een voetstuk volgt daarom zijn toren of schrijn, en de vlaggen van een Beest gelden pas als zijn quest loopt.
         */
        struct TerminalLink {
            std::uint32_t m_Terminal, m_Gate;
        };
        struct BeastFlag {
            std::uint32_t m_Flag;
            int m_Beast;
        };
#include "terminal_links.inc"
        struct BeastGate {
            std::uint32_t m_Quest, m_Clear, m_AllTerminals;
        };
        constexpr BeastGate BeastGates[] = {
            { Crc32("Wind_Relic_Activated"), Crc32("Clear_RemainsWind"), Crc32("Access_AllTerminalWind") },
            { Crc32("Water_Relic_Activated"), Crc32("Clear_RemainsWater"), Crc32("Access_AllTerminalWater") },
            { Crc32("Fire_Relic_Activated"), Crc32("Clear_RemainsFire"), Crc32("Access_AllTerminalFire") },
            { Crc32("Electric_Relic_Activated"), Crc32("Clear_RemainsElectric"), Crc32("Access_AllTerminalElectric") },
        };

        constexpr std::uint32_t RelicFinished[] = { Crc32("Wind_Relic_Finished"), Crc32("Water_Relic_Finished"), Crc32("Fire_Relic_Finished"),
            Crc32("Electric_Relic_Finished") };

        bool IsTowerTerminal(std::uint32_t hash) {
            for (const auto& link : TerminalLinks)
                if (link.m_Terminal == hash)
                    return true;
            return false;
        }

        int BeastOfFlag(std::uint32_t hash) {
            for (const auto& f : BeastFlags)
                if (f.m_Flag == hash)
                    return f.m_Beast;
            return -1;
        }

        /* Queststappen (tools/build_sync_flags.py, groep 5). */
        constexpr int GroupQuest = 5;

        /* Koroks die bij deze speler eerst op nul moeten (korok_reset.hpp) ; alleen de speldraad. */
        coop::korok_reset::List s_KorokReset, s_OldReset;

        std::uint32_t s_KorokLoad = 0;   /* laatste spelstand waarvan de wereld ook echt geladen is (saves::KorokMark) */

        bool WaitsForReset(std::uint32_t hash) {
            using namespace coop::korok_reset;
            return (s_KorokReset.Has(hash) && g_Ready[Koroks].load(std::memory_order_relaxed) != s_KorokReset.m_Tag)
                || (s_OldReset.Has(hash) && g_Ready[Leftovers].load(std::memory_order_relaxed) != s_OldReset.m_Tag);
        }

        /*
         * Partageable : dans la liste blanche (groupe actif), sauvegarde, modifiable par le
         * programme (sauf groupe 1 : les tours ne sont posees que par un evenement), pas
         * dans la liste privee, jamais vu repasser a 0.
         */
        bool Shareable(std::uintptr_t flag, int index, std::uint32_t hash) {
            const int group = coop::config::SyncFlagGroup(hash);
            if (group <= 0 || (coop::config::g_ShareGroups & (1u << group)) == 0)
                return false;
            if (WaitsForReset(hash))
                return false;
            if (std::binary_search(std::begin(ShrineTerminalFlags), std::end(ShrineTerminalFlags), hash))
                return false;
            if (std::binary_search(std::begin(QuestLocalFlags), std::end(QuestLocalFlags), hash))
                return false;
            if (coop::config::g_Critters && std::binary_search(std::begin(BlupeeFlags), std::end(BlupeeFlags), hash))
                return false;
            if (group == 2 && IsTowerTerminal(hash))
                return false; /* volgt zijn toren, zie RepairTerminals */
            for (const auto& map : BeastMaps)
                if (map.m_DownloadTerminal == hash)
                    return false;
            for (const auto& boss : BeastBosses)
                if (boss.m_Removal == hash)
                    return false;
            std::uint8_t props = 0;
            const std::uint8_t need = group == 1 || group == GroupQuest ? Prop_Save : (Prop_Save | Prop_Writable);
            if (!Read(flag + 0x9, props) || (props & need) != need)
                return false;
            if (index >= 0 && index < MaxBools && s_Toggles[index])
                return false;
            for (const auto h : s_Private)
                if (h == hash)
                    return false;
            return true;
        }

        /* Queststappen die op een rustig moment wachten : midden in een gesprek of filmpje zou het spel er zelf in vastlopen
           of een melding overslaan. */
        std::uint32_t s_QuestWait[512];
        int s_QuestWaitCount = 0;

        /*
         * Vlaggen met een beloning (Korok, schrijn, Goddelijk Beest) wachten ook op een rustig moment : zijn beide spelers
         * tegelijk bij dezelfde Korok of monnik, dan kwam de vlag van de ander midden in ons eigen gesprek. Dan gaven wij de
         * noot of het teken, en daarna het spel nog een keer. Na ons gesprek staat onze eigen vlag er en is er niets te geven.
         * Ook niet in de tas van een proef (Eventide, Zwaardproef) : die verdwijnt daarna, met de beloning.
         */
        std::uint32_t s_RewardWait[1200];
        int s_RewardWaitCount = 0;
        bool s_WaitFull = false;                   /* iets paste niet : later opnieuw aan de server vragen */
        std::uint64_t s_EventMs = 0;               /* laatste beeld met een gesprek of filmpje */
        constexpr std::uint64_t RewardQuietMs = 1500;
        std::uint64_t s_RewardRetryMs = 0;         /* de tas nam een beloning niet aan : pas dan opnieuw */
        constexpr std::uint64_t RewardRetryMs = 10000;

        /* Nog te melden Koroks en schrijnen : gekregen van de partner, en hier gevonden en doorgegeven. */
        constexpr int DoneKorok = 0, DoneShrine = 1;
        int s_DoneByPartner[2] = {}, s_DoneHere[2] = {};

        /* true : staat er nu in (of al) ; vol : straks opnieuw vragen. */
        template <std::size_t N>
        void Hold(std::uint32_t (&list)[N], int& count, std::uint32_t hash) {
            for (int i = 0; i < count; i++)
                if (list[i] == hash)
                    return;
            if (count < static_cast<int>(N))
                list[count++] = hash;
            else
                s_WaitFull = true;
        }

        /* FlagProperties::mFlags : les bits 5 a 7 portent le ResetType (gdtFlag.h) ;
           1 = ResetOnBloodMoon. Mesure (essai e1) : 0x27 / 0x37 pour les drapeaux
           MainField_Enemy_*, 0x07 / 0x17 pour les coffres. */
        bool IsBloodMoonFlag(std::uintptr_t flag) {
            std::uint8_t props = 0;
            return Read(flag + 0x9, props) && (props >> 5) == 1;
        }

        /* Komt vanzelf terug zonder bloedmaan (fruit, erts, dieren, vaten...) : alleen delen op het moment zelf. */
        bool Regrows(std::uint32_t hash) {
            return coop::config::SyncFlagGroup(hash) == 10;
        }

        /* Les drapeaux sont tries par hachage (TriggerParam::getBoolIdx cherche par dichotomie). */
        int FindByHash(const PtrArray& bools, std::uint32_t hash, std::uintptr_t& outFlag) {
            int lo = 0, hi = bools.m_Num - 1;
            while (lo <= hi) {
                const int mid = (lo + hi) / 2;
                std::uintptr_t flag = 0;
                std::uint32_t h = 0;
                if (!Read(bools.m_Buffer + 8ull * mid, flag) || !Read(flag + s_HashOffset, h))
                    return -1;
                if (h == hash) {
                    outFlag = flag;
                    return mid;
                }
                if (h < hash)
                    lo = mid + 1;
                else
                    hi = mid - 1;
            }
            return -1;
        }

        /*
         * Cherche dans l'objet Manager la paire de pointeurs (&mFlagBuffer1, &mFlagBuffer)
         * de TriggerParamRef : deux pointeurs consecutifs vers l'interieur de l'objet,
         * distants de 8 octets. Renvoie le TriggerParam* principal (mFlagBuffer).
         */
        std::uintptr_t FindParam(std::uintptr_t mgr) {
            constexpr std::size_t Span = 0x2000;
            if (!coop::game::CanReadMemory(mgr, Span))
                return 0;
            /* Tout pointeur de l'objet vers un TriggerParam plausible (tableau de booleens a +0x8). */
            std::uintptr_t found = 0;
            int candidates = 0;
            for (std::size_t off = 0; off + 8 <= Span; off += 8) {
                std::uintptr_t p;
                std::memcpy(&p, reinterpret_cast<const void*>(mgr + off), 8);
                if (p < 0x10000000ull || (p & 7) != 0 || (p >= mgr && p < mgr + Span))
                    continue;
                PtrArray bools {};
                if (!Read(p + Param_BoolFlags, bools) || bools.m_Num < 500 || bools.m_Num > MaxBools
                    || bools.m_Num > bools.m_Max || (bools.m_Buffer & 7) != 0
                    || !coop::game::CanReadMemory(bools.m_Buffer, 8ull * bools.m_Num))
                    continue;
                candidates++;
                Logging.Log("[botw-coop] vlaggen : Manager=%lx, kandidaatbuffer op +0x%lx = %lx, %d booleans",
                    mgr, off, p, bools.m_Num);
#ifdef COOP_FLAG_DIAG
                {
                    int ones = 0, bad = 0;
                    for (int i = 0; i < bools.m_Num; i++) {
                        std::uintptr_t fl = 0;
                        std::uint8_t v = 0;
                        if (Read(bools.m_Buffer + 8ull * i, fl) && Read(fl + 0xb, v))
                            ones += v == 1;
                        else
                            bad++;
                    }
                    Logging.Log("[botw-coop] vlaggen diag : buffer +0x%lx : %d op 1, %d onleesbaar", off, ones, bad);
                    for (int i : { 0, 1, 100, 20000 }) {
                        std::uintptr_t fl = 0;
                        std::uint64_t w[3] = {};
                        if (Read(bools.m_Buffer + 8ull * i, fl) && coop::game::CanReadMemory(fl, 0x18))
                            std::memcpy(w, reinterpret_cast<const void*>(fl), 0x18);
                        Logging.Log("[botw-coop] vlaggen diag : buffer +0x%lx vlag %d @%lx : %016lx %016lx %016lx", off, i, fl, w[0], w[1], w[2]);
                    }
                }
#endif
                /*
                 * Mesure (essai fl4) : le premier tampon (mFlagBuffer1) ne contient que des
                 * objets-relais, chacun pointant vers le vrai drapeau du second tampon
                 * (mFlagBuffer). On garde le second, qui porte les valeurs.
                 */
                s_ParamOther = found;
                found = p;
            }
            if (candidates == 0)
                Logging.Log("[botw-coop] vlaggen : Manager=%lx, geen vlaggenbuffer gevonden in 0x%lx bytes", mgr, Span);
            return found;
        }
        /*
         * Mesure la disposition d'un drapeau booleen : le hachage du nom est renvoye
         * par la methode virtuelle getHash() (indice 2 : apres les deux destructeurs,
         * gdtFlag.h) ; on cherche ou il est range dans l'objet. La valeur est un octet
         * 0/1 juste apres la vtable (FlagT<bool>), verifie sur plusieurs drapeaux.
         */
        bool MeasureLayout(const PtrArray& bools) {
            int hashVotes[0x18] = {};
            int checked = 0;
            for (int i = 0; i < bools.m_Num && checked < 64; i += bools.m_Num / 64 + 1) {
                std::uintptr_t flag = 0, vtable = 0, fn = 0;
                if (!Read(bools.m_Buffer + 8ull * i, flag) || !Read(flag, vtable) || !InMain(vtable)
                    || !Read(vtable + 2 * 8, fn) || !InMain(fn) || !coop::game::CanReadMemory(flag, 0x18))
                    continue;
                const std::uint32_t hash = reinterpret_cast<std::uint32_t (*)(std::uintptr_t)>(fn)(flag);
                for (std::size_t off = 8; off + 4 <= 0x18; off += 4) {
                    std::uint32_t v;
                    std::memcpy(&v, reinterpret_cast<const void*>(flag + off), 4);
                    if (v == hash && hash != 0 && hash != 1)
                        hashVotes[off]++;
                }
                checked++;
            }
            int best = 0;
            for (int off = 8; off < 0x18; off += 4)
                if (hashVotes[off] > hashVotes[best])
                    best = off;
            Logging.Log("[botw-coop] vlaggen : %d vlaggen onderzocht, hash op +0x%x (%d overeenkomsten)",
                checked, best, hashVotes[best]);
            if (checked < 16 || hashVotes[best] < checked * 3 / 4)
                return false;
            s_HashOffset = static_cast<std::size_t>(best);
            /* Flag<bool> (gdtFlag.h) : mType +0x8, mProperties +0x9, mConfig +0xa, mValue +0xb, mHash +0xc.
               L'octet +0xb vaut (categorie << 1) | valeur : mesure (essai fv1, NOTES 5.46), la categorie est
               celle du catalogue GameData (Category). La valeur est donc le bit 0 seulement. */
            s_ValueOffset = 0xb;
            return true;
        }

        /* Valeur d'un drapeau booleen (bit 0 de l'octet +0xb). */
        bool ReadBoolValue(std::uintptr_t flag, std::uint8_t& value) {
            std::uint8_t raw = 0;
            if (!Read(flag + s_ValueOffset, raw))
                return false;
            value = raw & 1;
            return true;
        }

        /* Ecriture brute reservee aux sondes, sans notification au jeu. */
        [[maybe_unused]] void SetBoolValue(std::uintptr_t flag) {
            *reinterpret_cast<std::uint8_t*>(flag + s_ValueOffset) |= 1;
        }

        bool HasSaveProxy(std::size_t table, int index, std::uintptr_t flag) {
            PtrArray proxies {};
            std::uintptr_t proxy = 0, target = 0;
            return s_ParamOther != 0 && Read(s_ParamOther + table, proxies) && index >= 0 && index < proxies.m_Num
                && Read(proxies.m_Buffer + 8ull * index, proxy) && proxy != 0
                && Read(proxy + 0x8, target) && target == flag;
        }

        /* Terug naar 0 mag hier altijd : bij een vlag die maar een keer verandert (IsOneTrigger in GameData) weigert setBool dat
           (main+0x1138910), tenzij het laatste argument waar is. */
        bool SetSavedBoolValue(int index, std::uintptr_t flag, bool value = true) {
            if (!HasSaveProxy(Param_BoolFlags, index, flag))
                return false;

            /* Le jeu enregistre la modification dans TriggerParam::setBool. Ecrire seulement
               dans le tampon principal change la valeur lue, mais pas celle qui est sauvegardee. */
            using Setter = bool (*)(std::uintptr_t, bool, int, bool, bool);
            const auto base = exl::util::GetMainModuleInfo().m_Total.m_Start;
            const auto setBool = reinterpret_cast<Setter>(base + TriggerParamSetBool);
            return setBool(s_ParamOther, value, index, false, !value)
                && setBool(s_Param, value, index, false, !value);
        }

        bool SetSavedS32Value(int index, std::uintptr_t flag, std::int32_t value) {
            if (!HasSaveProxy(Param_S32Flags, index, flag))
                return false;
            using Setter = bool (*)(std::uintptr_t, std::int32_t, int, bool, bool);
            const auto base = exl::util::GetMainModuleInfo().m_Total.m_Start;
            const auto setS32 = reinterpret_cast<Setter>(base + TriggerParamSetS32);
            return setS32(s_ParamOther, value, index, false, false)
                && setS32(s_Param, value, index, false, false);
        }

        constexpr std::uint32_t FirstTowerActivation = Crc32("MapTower_07");

        struct TowerFlags {
            std::uint32_t m_Activation;
            std::uint32_t m_Location;
        };

        /* Le SaveFlag des points StartPos_TowerNN dans Map/MainField/Static.smubin
           est le compteur Location_MapTowerNN. La carte relevee vient de MapTower_NN. */
        constexpr TowerFlags Towers[] = {
            { Crc32("MapTower_01"), Crc32("Location_MapTower01") },
            { Crc32("MapTower_02"), Crc32("Location_MapTower02") },
            { Crc32("MapTower_03"), Crc32("Location_MapTower03") },
            { Crc32("MapTower_04"), Crc32("Location_MapTower04") },
            { Crc32("MapTower_05"), Crc32("Location_MapTower05") },
            { Crc32("MapTower_06"), Crc32("Location_MapTower06") },
            { FirstTowerActivation, Crc32("Location_MapTower07") },
            { Crc32("MapTower_08"), Crc32("Location_MapTower08") },
            { Crc32("MapTower_09"), Crc32("Location_MapTower09") },
            { Crc32("MapTower_10"), Crc32("Location_MapTower10") },
            { Crc32("MapTower_11"), Crc32("Location_MapTower11") },
            { Crc32("MapTower_12"), Crc32("Location_MapTower12") },
            { Crc32("MapTower_13"), Crc32("Location_MapTower13") },
            { Crc32("MapTower_14"), Crc32("Location_MapTower14") },
            { Crc32("MapTower_15"), Crc32("Location_MapTower15") },
        };

        /* Torens, voltooide schrijnen en bevrijde Beesten, zoals WORLD_PROGRESS in tools/relay.py. */
        int CountReal(const PtrArray& bools) {
            static std::uint32_t s_Shrines[200];
            if (s_Shrines[0] == 0)
                for (int i = 0; i < 200; i++) {
                    char name[24];
                    std::snprintf(name, sizeof(name), "Clear_Dungeon%03d", i);
                    s_Shrines[i] = Crc32(name);
                }
            int count = 0;
            const auto add = [&](std::uint32_t hash) {
                std::uintptr_t flag = 0;
                std::uint8_t value = 0;
                count += FindByHash(bools, hash, flag) >= 0 && ReadBoolValue(flag, value) && value == 1;
            };
            for (const TowerFlags& tower : Towers)
                add(tower.m_Activation);
            for (const std::uint32_t hash : s_Shrines)
                add(hash);
            for (const std::uint32_t hash : { Crc32("Clear_RemainsWind"), Crc32("Clear_RemainsWater"), Crc32("Clear_RemainsFire"), Crc32("Clear_RemainsElectric") })
                add(hash);
            return count;
        }

        std::uint32_t s_TowersWaitingForMap = 0;

        bool UnlockSharedTower(std::uint32_t hash, bool deferTravelPoint) {
            int number = 0;
            for (const TowerFlags& tower : Towers) {
                ++number;
                if (tower.m_Activation != hash)
                    continue;

                const auto bit = 1u << (number - 1);
                if (deferTravelPoint) {
                    if ((s_TowersWaitingForMap & bit) == 0) {
                        Logging.Log("[botw-coop] gedeelde toren : reispunt toren %d wacht op het sluiten van de kaart",
                            number);
                        s_TowersWaitingForMap |= bit;
                    }
                    coop::game::RevealMapTower(number);
                    return true;
                }

                PtrArray ints {};
                if (s_ParamOther == 0 || !Read(s_Param + Param_S32Flags, ints) || ints.m_Num <= 0
                    || ints.m_Num > 8192 || ints.m_Num > ints.m_Max
                    || !coop::game::CanReadMemory(ints.m_Buffer, 8ull * ints.m_Num))
                    return false;

                const auto base = exl::util::GetMainModuleInfo().m_Total.m_Start;
                using GetIndex = std::int32_t (*)(std::uintptr_t, std::uint32_t);
                const auto getIndex = reinterpret_cast<GetIndex>(base + TriggerParamGetS32Idx);
                const int index = getIndex(s_Param, tower.m_Location);
                std::uintptr_t flag = 0;
                std::int32_t current = 0;
                std::uint32_t locationHash = 0;
                if (index < 0 || index >= ints.m_Num
                    || !Read(ints.m_Buffer + 8ull * index, flag) || flag == 0
                    || !Read(flag + 0x1c, locationHash) || locationHash != tower.m_Location
                    || !Read(flag + 0x18, current)
                    || !HasSaveProxy(Param_S32Flags, index, flag))
                    return false;

                if (current == 0) {
                    if (!SetSavedS32Value(index, flag, 1))
                        return false;
                    Logging.Log("[botw-coop] gedeelde toren : reispunt %08x ontdekt", tower.m_Location);
                }
                s_TowersWaitingForMap &= ~bit;
                coop::game::RevealMapTower(number);
                return true;
            }
            return false;
        }

        bool BoolIs(const PtrArray& bools, std::uint32_t hash, std::uint8_t expected) {
            std::uintptr_t flag = 0;
            std::uint8_t value = 0;
            return FindByHash(bools, hash, flag) >= 0 && ReadBoolValue(flag, value) && value == expected;
        }

        bool CompleteSharedFirstTower(const PtrArray& bools) {
            /* Apres la tablette et la sortie du Sanctuaire de la Renaissance (Demo103_0).
               La reception peut arriver avant cette etape, ou pendant le propre evenement de ce joueur. */
            if (!BoolIs(bools, Crc32("IsGet_Obj_DRStone_Get"), 1)
                || !BoolIs(bools, Crc32("Open_StartPoint"), 1)
                || !BoolIs(bools, Crc32("IsPlayed_Demo103_0"), 1)
                || !BoolIs(bools, Crc32("IsDownloadDemo"), 0)
                || !BoolIs(bools, Crc32("SaveProhibition"), 0))
                return false;

            /* Etat de fin du premier terminal (Demo004_0), compare aux sauvegardes natives.
               La rencontre du vieil homme et les quatre sanctuaires restent jouables. */
            constexpr std::uint32_t hashes[] = {
                Crc32("FirstTower_Ready"), Crc32("FirstTower_Activated"),
                FirstTowerActivation, Crc32("MapTower_07_Demo"), Crc32("MapTower_DemoFirst"),
                Crc32("IsPlayed_Demo004_0"), Crc32("IsPlayed_Demo164_0"), Crc32("IsPlayed_Demo166_0"),
                Crc32("FirstTower_Finish"),
            };
            struct FlagState {
                std::uintptr_t m_Flag;
                int m_Index;
                std::uint8_t m_Value;
            };
            constexpr int count = sizeof(hashes) / sizeof(hashes[0]);
            FlagState states[count] {};
            for (int i = 0; i < count; ++i) {
                auto& state = states[i];
                state.m_Index = FindByHash(bools, hashes[i], state.m_Flag);
                if (state.m_Index < 0 || !ReadBoolValue(state.m_Flag, state.m_Value))
                    return false;
            }
            for (int i = 0; i < count - 1; ++i) {
                const auto& state = states[i];
                if (state.m_Value == 1)
                    continue;
                if (!SetSavedBoolValue(state.m_Index, state.m_Flag))
                    return false;
                s_LastBool[state.m_Index] = 1;
            }
            if (!UnlockSharedTower(FirstTowerActivation, false))
                return false;
            const auto& finish = states[count - 1];
            if (finish.m_Value == 0) {
                if (!SetSavedBoolValue(finish.m_Index, finish.m_Flag))
                    return false;
                s_LastBool[finish.m_Index] = 1;
                Logging.Log("[botw-coop] eerste toren van het Plateau geactiveerd door de partner");
            }
            return true;
        }

        /*
         * Recompenses pour les deux joueurs (demande de l'utilisateur, 2026-11-15) : la progression reste
         * partagee, et celui qui la recoit gagne aussi la recompense qu'il n'a pas eue en jeu.
         * - Korok trouve chez l'autre (groupe 6) : une graine de Korok (Obj_KorokNuts).
         * - Sanctuaire termine chez l'autre (Clear_DungeonNNN) : un embleme du triomphe
         *   (Obj_DungeonClearSeal), chacun le depense ensuite a la statue comme il veut.
         * - Creature divine liberee chez l'autre (Clear_Remains*) : la competence du Prodige (objet cle
         *   Obj_HeroSoul_*) et le drapeau de la cinematique de don, comme le fait le jeu lui-meme au
         *   chargement quand la competence manque (decompilation zeldaret/botw,
         *   uiPauseMenuDataMgr.cpp, « Add missing champion powers »).
         * Le drapeau n'est applique que s'il etait a 0 ici : une recompense par sanctuaire et par joueur.
         * Le receptacle de coeur des Creatures divines n'est pas donne (mecanisme non etudie).
         */
        bool BeastStarted(const PtrArray& bools, int beast) {
            return !BoolIs(bools, BeastGates[beast].m_Quest, 0) || !BoolIs(bools, BeastGates[beast].m_Clear, 0);
        }

        /* Verhaal rond dit Beest hier rond (zie RelicSteps) : bevrijd, of de quest is klaar. */
        bool RelicWhole(const PtrArray& bools, int beast) {
#ifdef COOP_TEST_KIT
            if (g_TestRelicOpen.load(std::memory_order_relaxed))
                return false;
#endif
            return BoolIs(bools, BeastGates[beast].m_Clear, 1) || BoolIs(bools, RelicFinished[beast], 1);
        }

        /* Stappen van de partner die hier nog overgenomen moeten worden (bit per rij van relic_steps::Rows). */
        std::uint32_t s_RelicWanted = 0;
        bool s_RelicRefused[std::size(BeastGates)] = {};

        /* IsPlayed-vlaggen die wij zelf zetten omdat een stap van de partner dat meebrengt : het filmpje is hier dus nog niet gezien. */
        std::uint32_t s_MarkedFilms[24] = {};
        int s_MarkedNext = 0;

        /* Vlag zetten zonder dat hij als « hier veranderd » naar de partner gaat. Vlaggen die het spel niet bewaart hebben geen plek in
           de save (SetLocalState). Bestaat hij niet, dan is er niets te doen. */
        bool PutFlag(const PtrArray& bools, std::uint32_t hash, bool value) {
            std::uintptr_t flag = 0;
            const int index = FindByHash(bools, hash, flag);
            if (index < 0 || BoolIs(bools, hash, value ? 1 : 0))
                return true;
            if (HasSaveProxy(Param_BoolFlags, index, flag) ? !SetSavedBoolValue(index, flag, value) : !SetLocalState(hash, value))
                return false;
            s_LastBool[index] = value ? 1 : 0;
            return true;
        }

        constexpr std::uint32_t BeastLocations[] = { Crc32("Location_RemainsWind"), Crc32("Location_RemainsWater"),
            Crc32("Location_RemainsFire"), Crc32("Location_RemainsElectric") };
        constexpr const char* BeastNames[] = { "Vah Medoh", "Vah Ruta", "Vah Rudania", "Vah Naboris" };

        /*
         * Verhaalstappen van de partner hier ook afvinken (relic_steps.hpp), op een rustig moment en niet midden in een eigen tocht.
         * Is het Beest al bevrijd, dan halen we alles wat nog mist in een keer in : ook de brug, de regen en de kanonnen kloppen dan.
         */
        void ApplyRelicSteps(const PtrArray& bools, bool quiet) {
            static const char* s_Waiting[std::size(BeastGates)] = {};
            static std::uint64_t s_Next = 0;
            const auto now = coop::clock::NowMs();
            if (!quiet || now < s_Next)
                return;
            s_Next = now + 1000;
            const auto is = [&](std::uint32_t hash, bool value) { return BoolIs(bools, hash, value ? 1 : 0); };
            for (int b = 0; b < static_cast<int>(std::size(BeastGates)); b++) {
                const bool whole = RelicWhole(bools, b) && !s_RelicRefused[b];
                const std::uint32_t wanted = whole ? s_RelicWanted | 1u << relic_steps::LastRow(b) : s_RelicWanted;
                const int target = relic_steps::Target(wanted, b, is);
                if (target < 0 || !is(BeastGates[b].m_Quest, true)) { /* het begin van de quest komt langs de gewone weg */
                    s_Waiting[b] = nullptr;
                    continue;
                }
                const auto& row = relic_steps::Rows[target];
                const relic_steps::Go go = relic_steps::MayApply(target, is);
                if (go == relic_steps::Go::Wait) {
                    if (s_Waiting[b] == nullptr)
                        Logging.Log("[botw-coop] quest : %s, stap %08x van de partner wacht (hier loopt zelf een tocht of gevecht)", BeastNames[b], row.m_Step);
                    s_Waiting[b] = BeastNames[b];
                    continue;
                }
                s_Waiting[b] = nullptr;
                int steps = 0, extra = 0, refused = 0;
                relic_steps::Apply(target, is, [&](std::uint32_t hash, bool value, bool step) {
                    if (!PutFlag(bools, hash, value)) {
                        refused++;
                        Logging.Log("[botw-coop] quest : vlag %08x -> %d GEWEIGERD door het spel", hash, value ? 1 : 0);
                        return;
                    }
                    (step ? steps : extra)++;
                    if (step) {
                        coop::quest_share::OnRemoteStep(hash);
                        Logging.Log("[botw-coop] quest : stap %08x van de partner hier ook gezet", hash);
                    } else if (value) {
                        s_MarkedFilms[s_MarkedNext++ % std::size(s_MarkedFilms)] = hash;
                    }
                });
                if (go == relic_steps::Go::EndEscort)
                    for (const std::uint32_t hash : relic_steps::EscortEnds)
                        PutFlag(bools, hash, false);
                std::int32_t location = 0;
                if (row.m_Location && !whole && ReadSavedS32(BeastLocations[b], location) && location == 0)
                    WriteSavedS32(BeastLocations[b], 0, 1);
                Logging.Log("[botw-coop] quest : %s samen afgevinkt tot stap %08x (%d stappen, %d vlaggen erbij, %d geweigerd%s)", BeastNames[b],
                    row.m_Step, steps, extra, refused, go == relic_steps::Go::EndEscort ? ", eigen tocht met Yunobo klaar" : "");
                if (s_RelicRefused[b] = refused != 0; refused != 0) /* niet blijven proberen : de server stuurt ze na het laden weer */
                    for (int i = 0; i < relic_steps::RowCount; i++)
                        if (relic_steps::Rows[i].m_Beast == b)
                            s_RelicWanted &= ~(1u << i);
                if (steps != 0 && !whole) {
                    char text[64];
                    std::snprintf(text, sizeof(text), coop::config::Tr("Ook bij jou afgevinkt: %s", "Ticked off for you too: %s"), BeastNames[b]);
                    coop::notify::Post(text);
                }
            }
        }

        /* Bevrijd door de partner, maar het filmpje waarin het Beest gaat zitten speelde hier nooit (te laat gekomen, of het kon niet) : dan
           staat er niets op zijn plek. Na SitWaitMs rustig buiten zetten we die vlag zelf ; het eigen filmpje van het spel is dan allang geweest. */
        constexpr std::uint64_t SitWaitMs = 300000;
        void SeatFreedBeasts(const PtrArray& bools, const char* stage, std::uint64_t now) {
            static std::uint64_t s_Since[std::size(coop::cutscene::LateFilms)] = {}, s_Next = 0;
            if (now < s_Next)
                return;
            s_Next = now + 1000;
            for (std::size_t i = 0; i < std::size(coop::cutscene::LateFilms); i++) {
                const auto& film = coop::cutscene::LateFilms[i];
                char name[64];
                std::snprintf(name, sizeof(name), "IsPlayed_%s", film.m_Event.data());
                if (film.m_Clear.empty() || std::strcmp(stage, "MainField") != 0 || !BoolIs(bools, Crc32(film.m_Clear.data()), 1)
                    || !BoolIs(bools, Crc32(name), 0)) {
                    s_Since[i] = 0;
                    continue;
                }
                if (s_Since[i] == 0)
                    s_Since[i] = now;
                if (now - s_Since[i] < SitWaitMs || coop::cutscene::IsPending(film.m_Event.data()))
                    continue;
                s_Since[i] = 0;
                Logging.Log("[botw-coop] quest : %s speelde hier nooit, het bevrijde Beest gaat toch op zijn plek zitten : %s", film.m_Event.data(),
                    PutFlag(bools, Crc32(name), true) ? "goed" : "GEWEIGERD");
            }
        }

        /* Net bevrijd : de stappen die nog misten nu ook ophalen. Yunobo loopt dan niet meer mee, zoals na het derde kanon. */
        void ReleaseRelicSteps(const PtrArray& bools) {
            static int s_Whole[std::size(BeastGates)] = { -1, -1, -1, -1 };
            for (int b = 0; b < static_cast<int>(std::size(BeastGates)); b++) {
                const int whole = RelicWhole(bools, b) ? 1 : 0;
                if (whole == 1 && s_Whole[b] == 0) {
                    g_StateRequested.store(true);
                    std::uintptr_t flag = 0;
                    constexpr std::uint32_t Follow = Crc32("Fire_Relic_NPC020_Follow");
                    if (b == 2 && BoolIs(bools, Follow, 1))
                        if (const int index = FindByHash(bools, Follow, flag); index >= 0 && SetSavedBoolValue(index, flag, false))
                            Logging.Log("[botw-coop] quest : Yunobo loopt niet meer mee, Rudania is bevrijd");
                }
                s_Whole[b] = whole;
            }
            /* Ruta door de partner bevrijd : ook de twee vlaggen van het gevecht die niet gedeeld worden. Anders blijft het
               hier altijd regenen en staat Sidon er dubbel. */
            /* Rudania door de partner bevrijd : de Eldin-brug zakt in Demo346_3, met Fire_Relic_Bridge (gedeeld) en deze vlag
               (niet gedeeld). Zonder die vlag bleef de brug hier omhoog staan. */
            static bool s_BridgeRefused = false;
            constexpr std::uint32_t BridgeDown = Crc32("Fire_Relic_DeathBridgeONOFF");
            if (!s_BridgeRefused && BoolIs(bools, BeastGates[2].m_Clear, 1) && BoolIs(bools, Crc32("Fire_Relic_Bridge"), 1)
                && BoolIs(bools, BridgeDown, 0)) {
                std::uintptr_t flag = 0;
                const int index = FindByHash(bools, BridgeDown, flag);
                const bool ok = index >= 0 && SetSavedBoolValue(index, flag);
                s_BridgeRefused = !ok;
                Logging.Log("[botw-coop] quest : Rudania is bevrijd, de Eldin-brug %s", ok ? "gaat ook hier omlaag" : "GEWEIGERD door het spel");
            }
            static bool s_RainRefused = false;
            if (!s_RainRefused && BoolIs(bools, BeastGates[1].m_Clear, 1) && BoolIs(bools, Crc32("Water_Relic_Step4"), 1)) {
                for (const auto hash : { Crc32("Water_Relic_Step2"), Crc32("Water_Relic_RainStop") }) {
                    std::uintptr_t flag = 0;
                    if (!BoolIs(bools, hash, 0))
                        continue;
                    const int index = FindByHash(bools, hash, flag);
                    const bool ok = index >= 0 && SetSavedBoolValue(index, flag);
                    s_RainRefused |= !ok;
                    Logging.Log("[botw-coop] quest : Ruta is bevrijd, vlag %08x %s", hash, ok ? "ook gezet" : "GEWEIGERD door het spel");
                }
            }
        }

        /*
         * Voetstukken en Beestenvlaggen die niet kloppen (zie TerminalLink). Alleen via het spel (setBool), nooit in de save.
         * - Tijdens het laden van een spelstand meteen : dan bestaat het voetstuk nog niet en komt het goed in de wereld.
         * - In het spel elke 2 s, niet tijdens een gesprek, filmpje of opslaan. Het spel zet het voetstuk zelf even voor zijn
         *   toren of deur aan : pas als de twee TerminalWaitMs lang niet kloppen grijpen we in. Een voetstuk dat er dan al
         *   staat leest zijn vlag niet meer ; het spel moet het opnieuw maken (ReloadMapActor).
         * De eerste toren (MapTower_07) blijft altijd zoals hij is.
         */
        constexpr std::uint64_t TerminalWaitMs = 15000;

        struct TerminalFix {
            std::uint32_t m_Hash;
            bool m_Value;
        };
        TerminalFix s_Fixes[std::size(TerminalLinks) + std::size(BeastFlags) + std::size(BeastGates)];

        /* Vult s_Fixes : eerst de voetstukken (terminals), dan de Beesten. sum : verandert als de lijst verandert. */
        int FindWrongTerminals(const PtrArray& bools, const bool (&open)[std::size(BeastGates)], int& terminals, std::uint32_t& sum) {
            int count = 0;
            sum = 0;
            const auto want = [&](std::uint32_t hash, bool value) {
                if (!BoolIs(bools, hash, value ? 0 : 1))
                    return;
                s_Fixes[count++] = { hash, value };
                sum = sum * 31 + hash;
            };
            for (const auto& link : TerminalLinks) {
                if (link.m_Gate == FirstTowerActivation)
                    continue;
                if (BoolIs(bools, link.m_Gate, 0))
                    want(link.m_Terminal, false);
                else if (BoolIs(bools, link.m_Gate, 1) && coop::config::SyncFlagGroup(link.m_Gate) == 1
                    && !std::binary_search(std::begin(ShrineTerminalFlags), std::end(ShrineTerminalFlags), link.m_Terminal))
                    want(link.m_Terminal, true); /* toren door de partner aangezet */
            }
            terminals = count;
            for (int b = 0; b < static_cast<int>(std::size(BeastGates)); b++)
                if (!open[b])
                    want(BeastGates[b].m_AllTerminals, false);
            for (const auto& f : BeastFlags)
                if (!open[f.m_Beast])
                    want(f.m_Flag, false);
            return count;
        }

        std::uint32_t s_RefusedSum = 0; /* lijst waarvan het spel vlaggen weigerde : dezelfde niet steeds opnieuw */

        void ApplyTerminalFixes(const PtrArray& bools, int count, std::uint32_t sum, const char* when) {
            if (sum == s_RefusedSum)
                return;
            int off = 0, on = 0, refused = 0;
            std::uint32_t first = 0;
            for (int i = 0; i < count; i++) {
                std::uintptr_t flag = 0;
                const int index = FindByHash(bools, s_Fixes[i].m_Hash, flag);
                if (index < 0 || !SetSavedBoolValue(index, flag, s_Fixes[i].m_Value)) {
                    if (refused++ == 0)
                        first = s_Fixes[i].m_Hash;
                    continue;
                }
                s_LastBool[index] = s_Fixes[i].m_Value ? 1 : 0; /* geen "vlag veranderd", en dus ook geen schakelaar */
                s_Toggles[index] = 0;
                (s_Fixes[i].m_Value ? on : off)++;
            }
            Logging.Log("[botw-coop] voetstukken : %s, %d vlaggen zonder open toren, schrijn of Beestenquest teruggezet, %d voetstukken"
                        " bij open torens aangezet, %d geweigerd (eerste %08x)", when, off, on, refused, first);
            s_RefusedSum = refused != 0 ? sum : 0;
        }

        /* Voetstukken die het spel opnieuw maakt : in het log of ze er weer staan. */
        struct TerminalReload {
            std::uint32_t m_HashId;   /* 0 : vrij */
            std::uint32_t m_OldId;
            std::uint64_t m_Ms;
        };
        TerminalReload s_Reloads[4];
        constexpr std::uint64_t ReloadMaxMs = 15000;

        struct TerminalActors {
            coop::game::ActorInfo m_List[8];
            int m_Count;
        };

        bool OnTerminalActor(const coop::game::ActorInfo& info, void* user) {
            auto& found = *static_cast<TerminalActors*>(user);
            if (info.m_HashId != 0 && info.m_Name != nullptr
                && (std::strncmp(info.m_Name, "FldObj_DownloadTerminal", 23) == 0 || std::strncmp(info.m_Name, "DgnObj_EntranceTerminal", 23) == 0))
                found.m_List[found.m_Count++] = info;
            return found.m_Count == static_cast<int>(std::size(found.m_List));
        }

        /* Een net rechtgezet voetstuk dat hier al staat. */
        void ReloadTerminals(int terminals) {
            TerminalActors found {};
            coop::game::ForEachListedActor(OnTerminalActor, &found);
            for (int i = 0; i < found.m_Count; i++) {
                const auto& info = found.m_List[i];
                const int index = coop::game::GetActorRevivalFlagIndex(info.m_Actor);
                const std::uint32_t hash = index >= 0 ? HashOfBoolIndex(index) : 0;
                for (int k = 0; k < terminals && hash != 0; k++) {
                    if (s_Fixes[k].m_Hash != hash)
                        continue;
                    const std::uint32_t id = coop::game::GetActorId(info.m_Actor);
                    const bool ok = coop::game::ReloadMapActor(info.m_Actor);
                    Logging.Log("[botw-coop] voetstukken : %s %08x staat hier al, %s", info.m_Name, info.m_HashId,
                        ok ? "het spel maakt hem opnieuw" : "opnieuw maken geweigerd");
                    for (TerminalReload& r : s_Reloads)
                        if (ok && r.m_HashId == 0) {
                            r = { info.m_HashId, id, coop::clock::NowMs() };
                            break;
                        }
                    break;
                }
            }
        }

        void WatchReloads() {
            bool any = false;
            for (const TerminalReload& r : s_Reloads)
                any |= r.m_HashId != 0;
            if (!any)
                return;
            TerminalActors found {};
            coop::game::ForEachListedActor(OnTerminalActor, &found);
            const auto now = coop::clock::NowMs();
            for (TerminalReload& r : s_Reloads) {
                if (r.m_HashId == 0)
                    continue;
                bool back = false;
                for (int i = 0; i < found.m_Count; i++)
                    back |= found.m_List[i].m_HashId == r.m_HashId && coop::game::GetActorId(found.m_List[i].m_Actor) != r.m_OldId;
                if (!back && now - r.m_Ms < ReloadMaxMs)
                    continue;
                Logging.Log("[botw-coop] voetstukken : %08x %s (%lu ms)", r.m_HashId, back ? "staat er weer" : "NIET teruggekomen",
                    static_cast<unsigned long>(now - r.m_Ms));
                r = {};
            }
        }

        std::uint32_t s_TerminalLoad = 0; /* laatste spelstand waarvan de wereld geladen is */
        bool s_TerminalOut = true;        /* sindsdien buiten de wereld geweest : de teller gaat al omhoog voor het laadscherm */

        /* Laadscherm van een spelstand, elke 5 beelden : drie keer dezelfde uitkomst, dan is de spelstand helemaal ingelezen. */
        void RepairTerminalsLoading(const PtrArray& bools) {
            static std::uint32_t s_Wrong = 0;
            static int s_Same = 0;
            for (TerminalReload& r : s_Reloads)
                r = {};
            if (!s_TerminalOut)
                s_RefusedSum = 0;
            s_TerminalOut = true;
            std::uint32_t load = 0;
            coop::saves::KorokMark(load);
            if (load == s_TerminalLoad || coop::saves::SaveBusy()) {
                s_Same = 0;
                return;
            }
            bool open[std::size(BeastGates)];
            for (int b = 0; b < static_cast<int>(std::size(BeastGates)); b++)
                open[b] = BeastStarted(bools, b);
            int terminals = 0;
            std::uint32_t sum = 0;
            const int count = FindWrongTerminals(bools, open, terminals, sum);
            s_Same = count != 0 && sum == s_Wrong ? s_Same + 1 : 0;
            s_Wrong = sum;
            if (s_Same < 2)
                return;
            s_Same = 0;
            ApplyTerminalFixes(bools, count, sum, "tijdens het laden");
        }

        void RepairTerminals(const PtrArray& bools) {
            static std::uint64_t s_Next = 0, s_Since = 0;
            static std::uint32_t s_Wrong = 0;
            static bool s_BeastOpen[std::size(BeastGates)] = {};
            if (s_TerminalOut) {
                coop::saves::KorokMark(s_TerminalLoad);
                s_RefusedSum = 0; /* wat tijdens het laden niet lukte, hier nog een keer */
            }
            s_TerminalOut = false;
            WatchReloads();
            const auto now = coop::clock::NowMs();
            if (coop::cutscene::IsEventActive() || coop::saves::SaveBusy() || !BoolIs(bools, Crc32("IsDownloadDemo"), 0)) {
                s_Since = 0;
                return;
            }
            if (now < s_Next)
                return;
            s_Next = now + 2000;
            ReleaseRelicSteps(bools);

            bool open[std::size(BeastGates)];
            for (int b = 0; b < static_cast<int>(std::size(BeastGates)); b++) {
                open[b] = BeastStarted(bools, b);
                if (open[b] && !s_BeastOpen[b])
                    g_StateRequested.store(true); /* de partner kan er al bezig zijn : zijn stappen kwamen niet door de poort */
                s_BeastOpen[b] = open[b];
            }
            int terminals = 0;
            std::uint32_t sum = 0;
            const int count = FindWrongTerminals(bools, open, terminals, sum);
            if (count == 0 || sum != s_Wrong || s_Since == 0 || sum == s_RefusedSum) {
                s_Wrong = sum;
                s_Since = count == 0 ? 0 : now;
                return;
            }
            if (now - s_Since < TerminalWaitMs)
                return;
            s_Since = 0;
            ApplyTerminalFixes(bools, count, sum, "in het spel");
            ReloadTerminals(terminals);
        }

        struct BeastReward {
            std::uint32_t m_Flag;
            const char*   m_Item;
            std::uint32_t m_DemoFlag;
            std::uint32_t m_HeartFlag;
        };
        constexpr BeastReward s_BeastRewards[] = {
            { Crc32("Clear_RemainsWind"),     "Obj_HeroSoul_Rito",   Crc32("IsPlayed_Demo119_0"),
                Crc32("MainFieldDungeon_Obj_HeartUtuwa_A_01_2805247992") },
            { Crc32("Clear_RemainsFire"),     "Obj_HeroSoul_Goron",  Crc32("IsPlayed_Demo116_0"),
                Crc32("MainFieldDungeon_Obj_HeartUtuwa_A_01_2224435968") },
            { Crc32("Clear_RemainsWater"),    "Obj_HeroSoul_Zora",   Crc32("IsPlayed_Demo122_0"),
                Crc32("MainFieldDungeon_Obj_HeartUtuwa_A_01_3046120871") },
            { Crc32("Clear_RemainsElectric"), "Obj_HeroSoul_Gerudo", Crc32("IsPlayed_Demo125_0"),
                Crc32("MainFieldDungeon_Obj_HeartUtuwa_A_01_3159171529") },
        };

        bool IsShrineCleared(std::uint32_t hash) {
            static std::uint32_t s_Hashes[200];
            static bool s_Ready = false;
            if (!s_Ready) {
                char name[24];
                for (int i = 0; i < 200; i++) {
                    std::snprintf(name, sizeof(name), "Clear_Dungeon%03d", i);
                    s_Hashes[i] = Crc32(name);
                }
                s_Ready = true;
            }
            for (const auto h : s_Hashes)
                if (h == hash)
                    return true;
            return false;
        }

        bool HasReward(std::uint32_t hash) {
            if (coop::config::SyncFlagGroup(hash) == 6 || IsShrineCleared(hash))
                return true;
            for (const auto& r : s_BeastRewards)
                if (r.m_Flag == hash)
                    return true;
            return false;
        }

        /* Wij staan zelf in de schrijn van deze vlag : de monnik is er nog en geeft zijn teken straks zelf. */
        bool InShrineOf(std::uint32_t hash, const char* stage) {
            constexpr char Prefix[] = "CDungeon/Dungeon";
            if (std::strncmp(stage, Prefix, sizeof(Prefix) - 1) != 0)
                return false;
            char name[40];
            std::snprintf(name, sizeof(name), "Clear_Dungeon%.8s", stage + sizeof(Prefix) - 1);
            return Crc32(name) == hash;
        }

        /*
         * Koroks binnen korok_wait::FarReach van Link. Komt de vlag van de partner terwijl wij bij dezelfde Korok staan, dan kan ons eigen
         * gesprek net beginnen (het filmpje moet nog laden) : dan kwam er een zaadje van ons en een van het spel. Zolang wij er
         * staan blijft hij dus van ons ; lopen wij door zonder hem aan te spreken, dan komt het zaadje alsnog.
         */
        struct NearKoroks {
            float m_Pos[3];
            std::uint32_t m_Flags[8];
            float m_Dist[8];
            int m_Count;
        };

        bool OnNearKorok(const coop::game::ActorInfo& info, void* user) {
            auto& near = *static_cast<NearKoroks*>(user);
            if (info.m_HashId == 0 || info.m_Name == nullptr || std::strncmp(info.m_Name, "Npc_HiddenKorok", 15) != 0)
                return false;
            const float dx = info.m_Pos[0] - near.m_Pos[0], dy = info.m_Pos[1] - near.m_Pos[1], dz = info.m_Pos[2] - near.m_Pos[2];
            const float dist = std::sqrt(dx * dx + dy * dy + dz * dz);
            const int index = dist <= coop::korok_wait::FarReach ? coop::game::GetActorRevivalFlagIndex(info.m_Actor) : -1;
            if (index >= 0) {
                near.m_Dist[near.m_Count] = dist;
                near.m_Flags[near.m_Count++] = HashOfBoolIndex(index);
            }
            return near.m_Count == static_cast<int>(std::size(near.m_Flags));
        }

        bool KorokIsNear(std::uint32_t hash, NearKoroks& near) {
            if (near.m_Count < 0) {
                near.m_Count = 0;
                coop::game::PlayerState st;
                if (coop::game::ReadPlayer(st)) {
                    std::memcpy(near.m_Pos, st.m_Pos, sizeof(near.m_Pos));
                    coop::game::ForEachListedActor(OnNearKorok, &near);
                }
            }
            float dist = -1.0f;
            for (int i = 0; i < near.m_Count; i++)
                if (near.m_Flags[i] == hash)
                    dist = near.m_Dist[i];
            static coop::korok_wait::Waits s_Waits;
            return s_Waits.Hold(hash, dist, coop::clock::NowMs());
        }

        /*
         * Hartcontainer van de baas, voor wie niet in het Beest was (of hem liet liggen) toen de partner het bevrijdde : daarna
         * kun je er niet meer in. De vlag van die container zegt of deze speler hem al heeft, dus het blijft bij een. Onwaar :
         * later opnieuw.
         */
        bool GiveBeastHeart(const PtrArray& bools, std::uint32_t taken) {
            constexpr std::int32_t Container = 4, Most = 120; /* kwarten */
            std::uintptr_t flag = 0;
            const int index = FindByHash(bools, taken, flag);
            std::uint8_t have = 1;
            std::int32_t hearts = 0;
            if (index < 0 || !ReadBoolValue(flag, have) || have != 0)
                return true;
            if (!ReadSavedS32(Crc32("MaxHartValue"), hearts) || !SetSavedBoolValue(index, flag))
                return false;
            const bool ok = hearts >= Most || coop::game::SetMaxHearts(std::min(hearts + Container, Most));
            if (ok) {
                s_LastBool[index] = 1;
                /* Ligt hij hier nog (wij stonden ook in het Beest) : weghalen, anders pakt onze speler er twee. */
                coop::objects::OnRemoteFlagSet(taken, false);
            } else {
                SetSavedBoolValue(index, flag, false);
            }
            Logging.Log("[botw-coop] beloning : hartcontainer van het Beest %08x %s (%d kwarten)", taken, ok ? "gegeven" : "NIET gegeven", hearts);
            return ok;
        }

        /* Onwaar : het spel nam de beloning niet aan ; dan mag de vlag ook niet blijven staan. */
        bool GiveReward(const PtrArray& bools, std::uint32_t hash) {
            if (!coop::config::g_ShareRewards)
                return true;
            const char* item = nullptr;
            std::uint32_t demo = 0;
            int done = -1;
            if (IsShrineCleared(hash)) {
                item = "Obj_DungeonClearSeal";
                done = DoneShrine;
            } else if (coop::config::SyncFlagGroup(hash) == 6) {
                /* Korok trouve par l'autre (groupe 6 de la liste blanche) : sa graine aussi
                   (Obj_KorokNuts, nom de la decompilation, uiPauseMenuDataMgr.cpp). */
                item = "Obj_KorokNuts";
                done = DoneKorok;
            } else {
                for (const auto& r : s_BeastRewards)
                    if (r.m_Flag == hash) {
                        item = r.m_Item;
                        demo = r.m_DemoFlag;
                        if (!GiveBeastHeart(bools, r.m_HeartFlag))
                            return false;
                    }
            }
            if (item == nullptr)
                return true;
            int before = 0, after = 0;
            coop::game::PouchEntry stack;
            const int had = coop::game::FindPouchStack(item, stack) ? stack.m_Value : 0;
            const bool ok = coop::game::AddInventoryItem(item, 1, before, after);
            if (ok && done >= 0)
                s_DoneByPartner[done]++;
            if (ok && demo != 0) {
                std::uintptr_t f = 0;
                const int index = FindByHash(bools, demo, f);
                if (index >= 0 && !SetSavedBoolValue(index, f))
                    Logging.Log("[botw-coop] beloning : cutscenevlag %08x niet toegepast", demo);
            }
            const int have = coop::game::FindPouchStack(item, stack) ? stack.m_Value : 0;
            Logging.Log("[botw-coop] beloning : voortgang %08x van de partner -> %s %s (aantal %d -> %d, objecten %d -> %d)",
                hash, item, ok ? "gegeven" : "GEWEIGERD door het spel", had, have, before, after);
            return ok;
        }

        relic_news::News s_RelicNews;

        /* Zie relic_news.hpp. */
        void PostRelicNews(std::uint64_t now) {
            relic_news::Line line;
            while (s_RelicNews.Next(now, line)) {
                char text[96];
                const auto name = coop::net_probe::ShortName(line.m_From, relic_news::NameChars);
                std::snprintf(text, sizeof(text), "%s %s", name.c, coop::config::Tr(line.m_Step->m_Nl, line.m_Step->m_En));
                coop::notify::Post(text);
                Logging.Log("[botw-coop] quest : speler %d deed verhaalstap %s%s", line.m_From, line.m_Step->m_Name,
                    line.m_Ahead ? ", wij liepen achter" : "");
            }
        }

        /* Een melding voor alles van de laatste seconden samen ; de banner heeft plaats voor een korte regel. */
        void PostRewards() {
            using coop::config::Tr;
            static int s_Seen = 0;
            const int total = s_DoneByPartner[0] + s_DoneByPartner[1] + s_DoneHere[0] + s_DoneHere[1];
            const bool grows = total != s_Seen;
            s_Seen = total;
            if (total == 0 || grows)
                return; /* er komt misschien nog meer */
            const char* const one[] = { Tr("Korok klaar voor allebei: +1 zaadje", "Korok done for both: +1 seed"),
                                        Tr("Schrijn klaar voor allebei: +1 zegen", "Shrine done for both: +1 orb") };
            const char* const more[] = { Tr("%d Koroks klaar voor allebei: +%d zaadjes", "%d Koroks done for both: +%d seeds"),
                                         Tr("%d schrijnen klaar voor allebei: +%d zegens", "%d shrines done for both: +%d orbs") };
            const char* const both[] = { Tr("Korok klaar voor jullie allebei", "Korok done for both of you"),
                                         Tr("Schrijn klaar voor jullie allebei", "Shrine done for both of you") };
            const char* const later[] = { Tr("Korok klaar, je partner krijgt hem ook", "Korok done, your partner gets it too"),
                                          Tr("Schrijn klaar, je partner krijgt hem ook", "Shrine done, your partner gets it too") };
            for (int k = 0; k < 2; k++) {
                char msg[64];
                if (const int n = s_DoneByPartner[k]; n > 0) {
                    if (n == 1)
                        std::snprintf(msg, sizeof(msg), "%s", one[k]);
                    else
                        std::snprintf(msg, sizeof(msg), more[k], n, n);
                    coop::notify::Post(msg);
                }
                if (s_DoneHere[k] > 0)
                    coop::notify::Post(coop::session::g_Remote.Id() != 0 ? both[k] : later[k]);
                s_DoneByPartner[k] = s_DoneHere[k] = 0;
            }
            s_Seen = 0;
        }

        /* Plaatsen van de 900 Korokvlaggen in de tabel (gesorteerd op hash, dus vast) ; in stukjes opgezocht. */
        constexpr int KorokCount = 900;
        constexpr int GroupKorok = 6;
        int s_KorokIndex[KorokCount];
        int s_KorokIndexed = 0;        /* -1 : de lijst klopt niet, dan blijft de teller zoals hij is */

        void IndexKoroks(const PtrArray& bools) {
            static std::uint32_t s_Hashes[KorokCount];
            if (s_KorokIndexed < 0 || s_KorokIndexed == KorokCount)
                return;
            if (s_KorokIndexed == 0 && coop::config::SyncFlagsOfGroup(GroupKorok, s_Hashes, KorokCount) != KorokCount) {
                s_KorokIndexed = -1;
                return;
            }
            for (int n = 0; n < 60 && s_KorokIndexed < KorokCount; n++) {
                std::uintptr_t flag = 0;
                const int index = FindByHash(bools, s_Hashes[s_KorokIndexed], flag);
                if (index < 0) {
                    Logging.Log("[botw-coop] koroks : vlag %08x staat niet in de tabel, teller niet bijgehouden", s_Hashes[s_KorokIndexed]);
                    s_KorokIndexed = -1;
                    return;
                }
                s_KorokIndex[s_KorokIndexed++] = index;
            }
        }

        int FoundKoroks() {
            int found = 0;
            for (int i = 0; i < s_KorokIndexed; i++)
                found += s_LastBool[s_KorokIndex[i]] == 1;
            return found;
        }

        /*
         * Het spel telt de gevonden Koroks apart (HiddenKorok_Number, Demo017_0 : zaadje, vlag, dan de teller). Een Korok van de
         * partner zette alleen de vlag, en het terugzetten ook : dan klopte dat aantal niet meer. Op een rustig moment is het
         * gelijk aan het aantal vlaggen.
         */
        void SyncKorokNumber() {
            constexpr std::uint32_t Number = Crc32("HiddenKorok_Number");
            static int s_Previous = -1;
            if (s_KorokIndexed != KorokCount)
                return;
            const int found = FoundKoroks();
            const bool steady = found == s_Previous;
            s_Previous = found;
            std::int32_t number = 0;
            if (!steady || !ReadSavedS32(Number, number) || number == found)
                return;
            const bool ok = WriteSavedS32(Number, number, found);
            static int s_Logs = 0;
            if (s_Logs++ < 40)
                Logging.Log("[botw-coop] koroks : teller %d -> %d %s", number, found, ok ? "gezet" : "GEWEIGERD");
        }

        bool IsFountain(std::uint32_t hash) {
            constexpr std::uint32_t Fountains[] = { Crc32("RevivalGreatFairy1"), Crc32("RevivalGreatFairy2"), Crc32("RevivalGreatFairy3"),
                Crc32("RevivalGreatFairy4"), Crc32("RevivalGreatFairy5") };
            for (const auto f : Fountains)
                if (f == hash)
                    return true;
            return false;
        }

        /* Fonteinen die een ander betaalde (fountain_rules.hpp) : telling, volgende prijs en wat de feeen erover zeggen. */
        void SyncFountains(const PtrArray& bools, bool quiet) {
            namespace rules = coop::fountain_rules;
            constexpr std::uint32_t Counted = Crc32("FairyRevivalNum"), Price = Crc32("AmountRupeeForNextRevivalFountain");
            constexpr std::uint32_t Fairy[rules::Fairies] = { Crc32("RevivalGreatFairy1"), Crc32("RevivalGreatFairy2"),
                Crc32("RevivalGreatFairy3"), Crc32("RevivalGreatFairy4") };
            constexpr std::uint32_t Tell[rules::Fairies] = { Crc32("IsOtherFairyRevivalForGreatFairy1"), Crc32("IsOtherFairyRevivalForGreatFairy2"),
                Crc32("IsOtherFairyRevivalForGreatFairy3"), Crc32("IsOtherFairyRevivalForGreatFairy4") };
            static std::uint64_t s_Since = 0;
            const auto now = coop::clock::NowMs();
            int open = 0;
            for (const auto f : Fairy)
                open += BoolIs(bools, f, 1);
            std::int32_t counted = -1, price = 0;
            if (!quiet || coop::config::SyncFlagGroup(Fairy[0]) <= 0 || !ReadSavedS32(Counted, counted) || !ReadSavedS32(Price, price)
                    || !rules::Behind(open, counted)) {
                s_Since = 0;
                return;
            }
            if (s_Since == 0)
                s_Since = now;
            if (now - s_Since < rules::WaitMs)
                return;
            s_Since = 0;
            /* De prijs eerst : lukt de telling daarna niet, dan komt dit vanzelf nog een keer. */
            bool ok = (price == rules::NextPrice(open) || WriteSavedS32(Price, price, rules::NextPrice(open)));
            const auto set = [&](std::uint32_t hash) {
                std::uintptr_t flag = 0;
                const int idx = FindByHash(bools, hash, flag);
                ok = idx >= 0 && SetSavedBoolValue(idx, flag) && ok;
            };
            for (const auto f : Tell)
                set(f);
            if (counted == 0 && open == 1 && BoolIs(bools, Fairy[2], 1))
                set(Crc32("IsFirstFairyEqualsGreatFairy02"));
            ok = ok && WriteSavedS32(Counted, counted, open);
            static coop::log_budget::Budget s_Logs { 20 };
            if (s_Logs.Allow())
                Logging.Log("[botw-coop] fonteinen : %d open, telling was %d, volgende prijs %d -> %d %s", open, counted, price,
                    rules::NextPrice(open), ok ? "gezet" : "GEWEIGERD");
        }

        /*
         * De Koroks uit de lijst van de server een keer op nul (korok_reset.hpp), met hun zaadjes. Alles in een beeld en niet
         * tijdens het opslaan, dus een spelstand heeft alles of niets ; het kenmerk gaat met dezelfde spelstand mee.
         */
        void ResetKoroks(const PtrArray& bools, bool quiet) {
            static std::uint32_t s_Version = 0;
            static std::uint64_t s_RetryMs = 0;
            auto& ready = coop::korok_reset::g_Ready[coop::korok_reset::Koroks];
            coop::korok_reset::g_List[coop::korok_reset::Koroks].Take(s_Version, s_KorokReset);
            std::uint32_t load = 0;
            const std::uint32_t mark = coop::saves::KorokMark(load);
            /* Net een andere spelstand gelezen, maar de vlaggen zijn nog die van de vorige : wachten op het laden. */
            if (load != s_KorokLoad || s_KorokReset.m_Tag == 0) {
                ready.store(0, std::memory_order_release);
                return;
            }
            if (mark == s_KorokReset.m_Tag) {
                ready.store(mark, std::memory_order_release);
                return;
            }
            ready.store(0, std::memory_order_release);
            const auto now = coop::clock::NowMs();
            if (!quiet || !s_HaveSnapshot || now < s_RetryMs)
                return;
            const auto finish = [&] {
                if (!coop::saves::SetKorokMark(s_KorokReset.m_Tag, load))
                    return false;
                ready.store(s_KorokReset.m_Tag, std::memory_order_release);
                g_StateRequested.store(true); /* wat de partner intussen vond, hoort nu ook hier */
                return true;
            };
            if (s_KorokReset.m_Done) {
                if (finish())
                    Logging.Log("[botw-coop] koroks : %d Koroks stonden hier al op nul, kenmerk %08x", s_KorokReset.m_Count, s_KorokReset.m_Tag);
                return;
            }
            if (s_KorokIndexed != KorokCount && s_KorokIndexed >= 0)
                return; /* eerst weten hoeveel andere er gevonden zijn */
            s_RetryMs = now + 10000;
            int index[coop::korok_reset::MaxFlags];
            int count = 0;
            for (int i = 0; i < s_KorokReset.m_Count; i++) {
                std::uintptr_t flag = 0;
                std::uint8_t value = 0;
                const int idx = FindByHash(bools, s_KorokReset.m_Flags[i], flag);
                if (idx < 0 || coop::config::SyncFlagGroup(s_KorokReset.m_Flags[i]) != GroupKorok)
                    continue; /* alleen Koroks */
                if (!ReadBoolValue(flag, value) || !HasSaveProxy(Param_BoolFlags, idx, flag)) {
                    Logging.Log("[botw-coop] koroks : vlag %08x niet te schrijven, niets teruggezet", s_KorokReset.m_Flags[i]);
                    return;
                }
                if (value == 1)
                    index[count++] = idx;
            }
            coop::game::PouchEntry seeds;
            const int had = coop::game::FindPouchStack("Obj_KorokNuts", seeds) ? seeds.m_Value : 0;
            const int others = s_KorokIndexed == KorokCount ? FoundKoroks() - count : 0;
            const int take = coop::korok_reset::SeedsToTake(had, count, others);
            if (take > 0 && coop::game::TakePouchItem(seeds, take, true) != coop::game::TakeResult::Taken) {
                Logging.Log("[botw-coop] koroks : %d zaadjes niet weg te halen, niets teruggezet", take);
                return;
            }
            int cleared = 0;
            for (int i = 0; i < count; i++) {
                std::uintptr_t flag = 0;
                Read(bools.m_Buffer + 8ull * index[i], flag);
                if (!SetSavedBoolValue(index[i], flag, false))
                    continue;
                s_LastBool[index[i]] = 0;
                s_Toggles[index[i]] = 0; /* geen vlag die heen en weer gaat */
                cleared++;
            }
            const bool marked = cleared == count && finish();
            Logging.Log("[botw-coop] koroks : %d van %d teruggezet, zaadjes %d -> %d (%d andere Koroks gevonden), kenmerk %08x %s", cleared, count,
                had, had - take, others, s_KorokReset.m_Tag, marked ? "gezet" : "GEWEIGERD");
            if (cleared > 0) {
                char msg[64];
                std::snprintf(msg, sizeof(msg), coop::config::Tr("%d oude Koroks staan weer op nul", "%d old Koroks have been reset"), cleared);
                coop::notify::Post(msg);
            }
        }

        struct LeftoverActors {
            const int* m_Index; /* vlaggen die nog op nul moeten */
            int m_IndexCount;
            int m_Here;         /* zoveel van die voorwerpen zijn hier geladen */
            char m_Name[64];    /* een ervan, voor het logboek */
        };

        bool OnLeftoverActor(const coop::game::ActorInfo& info, void* user) {
            auto& found = *static_cast<LeftoverActors*>(user);
            const int index = coop::game::GetActorRevivalFlagIndex(info.m_Actor);
            for (int i = 0; i < found.m_IndexCount && index >= 0; i++)
                if (found.m_Index[i] == index) {
                    if (found.m_Here++ == 0)
                        std::snprintf(found.m_Name, sizeof(found.m_Name), "%s", info.m_Name != nullptr ? info.m_Name : "?");
                    break;
                }
            return false;
        }

        /*
         * Kaartvoorwerpen uit een oude wereld een keer op nul, net als de Koroks hierboven : alles in een beeld, het kenmerk in
         * dezelfde spelstand. Is er een van hier geladen, dan wachten we tot Link daar weg is : een brandende lantaarn bleef ook na
         * opnieuw maken branden en zette zijn vlag na 15 s weer op 1 (gezien 23-12-2026).
         */
        void ResetLeftovers(const PtrArray& bools, bool quiet) {
            constexpr int Kind = coop::korok_reset::Leftovers;
            static std::uint32_t s_Version = 0;
            static std::uint64_t s_RetryMs = 0;
            auto& ready = coop::korok_reset::g_Ready[Kind];
            coop::korok_reset::g_List[Kind].Take(s_Version, s_OldReset);
            std::uint32_t load = 0;
            const std::uint32_t mark = coop::saves::KorokMark(load, Kind);
            const bool known = load == s_KorokLoad && s_OldReset.m_Tag != 0;
            ready.store(known && mark == s_OldReset.m_Tag ? mark : 0, std::memory_order_release);
            const auto now = coop::clock::NowMs();
            if (!known || mark == s_OldReset.m_Tag || !quiet || !s_HaveSnapshot || now < s_RetryMs)
                return;
            s_RetryMs = now + 10000;
            int index[coop::korok_reset::MaxFlags], count = 0, skipped = 0, cleared = 0;
            for (int i = 0; i < s_OldReset.m_Count && !s_OldReset.m_Done; i++) {
                std::uintptr_t flag = 0;
                std::uint8_t value = 0;
                const int idx = FindByHash(bools, s_OldReset.m_Flags[i], flag);
                const int group = coop::config::SyncFlagGroup(s_OldReset.m_Flags[i]);
                if (idx < 0 || group <= 1 || group == GroupQuest || group == GroupKorok) {
                    skipped++; /* alleen kaartvoorwerpen : nooit voortgang, een queststap of een Korok */
                    continue;
                }
                if (!ReadBoolValue(flag, value) || !HasSaveProxy(Param_BoolFlags, idx, flag)) {
                    Logging.Log("[botw-coop] oude resten : vlag %08x niet te schrijven, niets teruggezet", s_OldReset.m_Flags[i]);
                    return;
                }
                if (value == 1)
                    index[count++] = idx;
            }
            static int s_Waiting = 0;
            LeftoverActors here { index, count, 0, {} };
            if (count > 0)
                coop::game::ForEachListedActor(OnLeftoverActor, &here);
            if (here.m_Here > 0) {
                if (here.m_Here != s_Waiting)
                    Logging.Log("[botw-coop] oude resten : %d van %d hier geladen (%s), wachten tot Link daar weg is", here.m_Here, count,
                        here.m_Name);
                s_Waiting = here.m_Here;
                return;
            }
            s_Waiting = 0;
            for (int i = 0; i < count; i++) {
                std::uintptr_t flag = 0;
                Read(bools.m_Buffer + 8ull * index[i], flag);
                if (!SetSavedBoolValue(index[i], flag, false))
                    continue;
                s_LastBool[index[i]] = 0;
                s_Toggles[index[i]] = 0;
                cleared++;
            }
            const bool marked = cleared == count && coop::saves::SetKorokMark(s_OldReset.m_Tag, load, Kind);
            if (marked) {
                ready.store(s_OldReset.m_Tag, std::memory_order_release);
                g_StateRequested.store(true); /* wat de partner intussen aanzette, hoort nu ook hier */
            }
            Logging.Log("[botw-coop] oude resten : %d van %d op nul (%d in de lijst, %d overgeslagen), kenmerk %08x %s",
                cleared, count, s_OldReset.m_Count, skipped, s_OldReset.m_Tag, marked ? "gezet" : "GEWEIGERD");
        }

    }

    /*
     * Minuteur de lune de sang. Source : decompilation 1.5.0, worldTimeMgr.cpp,
     * TimeMgr::calc_ : a chaque image le jeu relit mBloodMoonTimer dans le drapeau
     * numerique "WM_BloodyMoonTimer" (getF32), l'incremente, puis l'y reecrit. C'est
     * donc ce drapeau qu'il faut ecrire. TriggerParam::mF32Flags suit mS32Flags
     * (gdtTriggerParam.h), soit +0x28 ; la place de la valeur et du hachage dans le
     * drapeau est mesuree ici : hachage = CRC32 du nom, valeur = celle lue dans TimeMgr.
     */
    bool SetBloodMoonTimerFlag(float expectedLocal, float value) {
        constexpr std::size_t Param_F32Flags = 0x28;
        constexpr std::uint32_t Hash = Crc32("WM_BloodyMoonTimer");
        static std::uintptr_t s_Flag = 0;
        static std::size_t s_ValueOff = 0, s_HashOff = 0;
        static bool s_Logged = false;
        if (s_Param == 0)
            return false;

        std::uint32_t h = 0;
        if (s_Flag == 0 || !Read(s_Flag + s_HashOff, h) || h != Hash) {
            s_Flag = 0;
            PtrArray floats {};
            if (!Read(s_Param + Param_F32Flags, floats) || floats.m_Num <= 0 || floats.m_Num > 8192
                || floats.m_Num > floats.m_Max || !coop::game::CanReadMemory(floats.m_Buffer, 8ull * floats.m_Num)) {
                if (!s_Logged) {
                    s_Logged = true;
                    Logging.Log("[botw-coop] bloedmaan : tabel met numerieke vlaggen onleesbaar op +0x%lx", Param_F32Flags);
                }
                return false;
            }
            for (int i = 0; i < floats.m_Num && s_Flag == 0; i++) {
                std::uintptr_t flag = 0;
                if (!Read(floats.m_Buffer + 8ull * i, flag) || !coop::game::CanReadMemory(flag, 0x20))
                    continue;
                for (std::size_t off = 0xc; off <= 0x1c; off += 4) {
                    std::uint32_t v;
                    std::memcpy(&v, reinterpret_cast<const void*>(flag + off), 4);
                    if (v != Hash)
                        continue;
                    /* La valeur : l'autre case de 4 octets qui contient le minuteur lu dans TimeMgr. */
                    for (std::size_t voff = 0xc; voff <= 0x1c; voff += 4) {
                        float f;
                        std::memcpy(&f, reinterpret_cast<const void*>(flag + voff), 4);
                        if (voff != off && f > expectedLocal - 1.0f && f < expectedLocal + 1.0f) {
                            s_Flag = flag;
                            s_HashOff = off;
                            s_ValueOff = voff;
                        }
                    }
                }
            }
            if (!s_Logged || s_Flag != 0) {
                Logging.Log("[botw-coop] bloedmaan : vlag WM_BloodyMoonTimer (%08x) %s tussen %d numerieke vlaggen (waarde op +0x%lx, hash op +0x%lx)",
                    Hash, s_Flag ? "gevonden" : "NIET GEVONDEN", floats.m_Num, s_ValueOff, s_HashOff);
                s_Logged = true;
            }
            if (s_Flag == 0) {
                /* Diagnostic, une fois : contenu brut des drapeaux qui portent ce hachage, et des trois premiers. */
                static bool s_Dumped = false;
                if (!s_Dumped) {
                    s_Dumped = true;
                    for (int i = 0; i < floats.m_Num; i++) {
                        std::uintptr_t flag = 0;
                        std::uint32_t w[8] = {};
                        if (!Read(floats.m_Buffer + 8ull * i, flag) || !coop::game::CanReadMemory(flag, 0x20))
                            continue;
                        std::memcpy(w, reinterpret_cast<const void*>(flag), 0x20);
                        bool has = i < 3;
                        for (auto v : w)
                            has = has || v == Hash;
                        if (has)
                            Logging.Log("[botw-coop] bloedmaan diag : numerieke vlag %d @%lx : %08x %08x %08x %08x %08x %08x %08x %08x (verwacht %.2f)",
                                i, flag, w[0], w[1], w[2], w[3], w[4], w[5], w[6], w[7], static_cast<double>(expectedLocal));
                    }
                }
                return false;
            }
        }
        if (!(value >= 0.0f && value < 100000.0f))
            return false;
        std::memcpy(reinterpret_cast<void*>(s_Flag + s_ValueOff), &value, sizeof(value));

        /*
         * Mesure (essai kp) : dans l'autre tampon, chaque drapeau numerique est un objet de
         * 0x18 octets : vtable, pointeur vers le vrai drapeau (+0x8), puis une copie de la
         * valeur (+0x10) en avance d'une image sur le drapeau. Quand l'heure s'ecoule, c'est
         * cette copie qui fait foi : le drapeau seul revient a sa valeur a l'image suivante.
         */
        static std::uintptr_t s_Proxy = 0;
        std::uintptr_t target = 0;
        if (s_Proxy == 0 || !Read(s_Proxy + 0x8, target) || target != s_Flag) {
            s_Proxy = 0;
            PtrArray others {};
            if (s_ParamOther != 0 && Read(s_ParamOther + Param_F32Flags, others) && others.m_Num > 0 && others.m_Num <= 8192
                && coop::game::CanReadMemory(others.m_Buffer, 8ull * others.m_Num)) {
                for (int i = 0; i < others.m_Num && s_Proxy == 0; i++) {
                    std::uintptr_t obj = 0;
                    if (Read(others.m_Buffer + 8ull * i, obj) && Read(obj + 0x8, target) && target == s_Flag
                        && coop::game::CanReadMemory(obj, 0x18))
                        s_Proxy = obj;
                }
            }
            static bool s_ProxyLogged = false;
            if (!s_ProxyLogged) {
                s_ProxyLogged = true;
                Logging.Log("[botw-coop] bloedmaan : kopie van de vlag in de andere buffer %s (%lx)",
                    s_Proxy ? "gevonden" : "NIET GEVONDEN", s_Proxy);
            }
        }
        if (s_Proxy != 0) {
            float copy = 0.0f;
            std::memcpy(&copy, reinterpret_cast<const void*>(s_Proxy + 0x10), 4);
            /* Garde-fou : la copie doit valoir a peu pres le minuteur local, sinon on n'y touche pas. */
            if (copy > expectedLocal - 1.0f && copy < expectedLocal + 1.0f)
                std::memcpy(reinterpret_cast<void*>(s_Proxy + 0x10), &value, sizeof(value));
        }
        return true;
    }

    /* Diagnostic (-DCOOP_MOON_DIAG) : contenu brut du drapeau WM_BloodyMoonTimer dans les deux tampons. */
    void LogMoonFlagState(const char* tag) {
        constexpr std::uint32_t Hash = Crc32("WM_BloodyMoonTimer");
        const std::uintptr_t params[2] = { s_Param, s_ParamOther };
        for (int k = 0; k < 2; k++) {
            PtrArray floats {};
            if (params[k] == 0 || !Read(params[k] + 0x28, floats) || floats.m_Num <= 0 || floats.m_Num > 8192
                || !coop::game::CanReadMemory(floats.m_Buffer, 8ull * floats.m_Num)) {
                Logging.Log("[botw-coop] maan diag %s : buffer %d (%lx) onleesbaar", tag, k, params[k]);
                continue;
            }
            int hits = 0;
            for (int i = 0; i < floats.m_Num; i++) {
                std::uintptr_t flag = 0;
                std::uint32_t w[12] = {};
                if (!Read(floats.m_Buffer + 8ull * i, flag) || !coop::game::CanReadMemory(flag, 0x30))
                    continue;
                std::memcpy(w, reinterpret_cast<const void*>(flag), 0x30);
                bool has = false;
                for (auto v : w)
                    has = has || v == Hash;
                if (!has)
                    continue;
                hits++;
                float f18, f14;
                std::memcpy(&f18, &w[6], 4);
                std::memcpy(&f14, &w[5], 4);
                Logging.Log("[botw-coop] maan diag %s : buffer %d nr.%d @%lx : %08x %08x %08x %08x %08x %08x %08x %08x %08x %08x %08x %08x (+0x14=%.2f +0x18=%.2f)",
                    tag, k, i, flag, w[0], w[1], w[2], w[3], w[4], w[5], w[6], w[7], w[8], w[9], w[10], w[11],
                    static_cast<double>(f14), static_cast<double>(f18));
            }
            if (hits != 0)
                continue;
            /* Hachage absent : on cherche la valeur elle-meme, dans chaque objet et dans ce qu'il pointe. */
            coop::game::WorldState world;
            if (!coop::game::ReadWorld(world))
                continue;
            const float want = world.m_BloodMoonTimer;
            for (int i = 0; i < floats.m_Num; i++) {
                std::uintptr_t flag = 0;
                std::uint32_t w[12] = {};
                if (!Read(floats.m_Buffer + 8ull * i, flag) || !coop::game::CanReadMemory(flag, 0x30))
                    continue;
                std::memcpy(w, reinterpret_cast<const void*>(flag), 0x30);
                bool near = false;
                for (auto v : w) {
                    float f;
                    std::memcpy(&f, &v, 4);
                    near = near || (f > want - 0.5f && f < want + 0.5f);
                }
                if (near || i == 14)
                    Logging.Log("[botw-coop] maan diag %s : buffer %d nr.%d @%lx : %08x %08x %08x %08x %08x %08x %08x %08x %08x %08x %08x %08x%s",
                        tag, k, i, flag, w[0], w[1], w[2], w[3], w[4], w[5], w[6], w[7], w[8], w[9], w[10], w[11], near ? " (waarde dichtbij)" : "");
                for (int q = 0; q < 6; q++) {
                    std::uintptr_t p;
                    std::memcpy(&p, &w[2 * q], 8);
                    std::uint32_t t[12] = {};
                    if (p < 0x10000000ull || (p & 3) != 0 || InMain(p) || !coop::game::CanReadMemory(p, 0x30))
                        continue;
                    std::memcpy(t, reinterpret_cast<const void*>(p), 0x30);
                    bool nearT = false;
                    for (auto v : t) {
                        float f;
                        std::memcpy(&f, &v, 4);
                        nearT = nearT || (f > want - 0.5f && f < want + 0.5f);
                    }
                    if (nearT || i == 14)
                        Logging.Log("[botw-coop] maan diag %s : buffer %d nr.%d +0x%x -> @%lx : %08x %08x %08x %08x %08x %08x %08x %08x %08x %08x %08x %08x%s",
                            tag, k, i, q * 8, p, t[0], t[1], t[2], t[3], t[4], t[5], t[6], t[7], t[8], t[9], t[10], t[11], nearT ? " (waarde dichtbij)" : "");
                }
            }
        }
    }

    bool SetNumberOfDaysFlag(int expectedLocal, int value) {
        /* Meme gabarit que les drapeaux a virgule (mesure, essai ka) : valeur a +0x18,
           hachage a +0x1c. Pour un entier c'est une deduction : on ne l'accepte que si
           la valeur lue a +0x18 est bien le compteur de jours lu dans TimeMgr. */
        constexpr std::size_t Param_S32Flags = 0x18, ValueOff = 0x18, HashOff = 0x1c;
        constexpr std::uint32_t Hash = Crc32("WM_NumberOfDays");
        static std::uintptr_t s_Flag = 0;
        static bool s_Logged = false;
        if (s_Param == 0 || value < 0 || value > 1000000)
            return false;

        std::uint32_t h = 0;
        if (s_Flag == 0 || !Read(s_Flag + HashOff, h) || h != Hash) {
            s_Flag = 0;
            PtrArray ints {};
            if (!Read(s_Param + Param_S32Flags, ints) || ints.m_Num <= 0 || ints.m_Num > 8192
                || ints.m_Num > ints.m_Max || !coop::game::CanReadMemory(ints.m_Buffer, 8ull * ints.m_Num))
                return false;
            std::uint32_t w[8] = {};
            for (int i = 0; i < ints.m_Num && s_Flag == 0; i++) {
                std::uintptr_t flag = 0;
                if (!Read(ints.m_Buffer + 8ull * i, flag) || !coop::game::CanReadMemory(flag, 0x20))
                    continue;
                std::memcpy(w, reinterpret_cast<const void*>(flag), 0x20);
                if (w[HashOff / 4] == Hash)
                    s_Flag = flag;
            }
            if (!s_Logged) {
                s_Logged = true;
                if (s_Flag != 0)
                    Logging.Log("[botw-coop] dagen : vlag WM_NumberOfDays (%08x) gevonden tussen %d gehele vlaggen : %08x %08x %08x %08x %08x %08x %08x %08x (lokale teller %d)",
                        Hash, ints.m_Num, w[0], w[1], w[2], w[3], w[4], w[5], w[6], w[7], expectedLocal);
                else
                    Logging.Log("[botw-coop] dagen : vlag WM_NumberOfDays (%08x) NIET GEVONDEN tussen %d gehele vlaggen", Hash, ints.m_Num);
            }
            if (s_Flag == 0)
                return false;
        }
        std::int32_t current = 0;
        std::memcpy(&current, reinterpret_cast<const void*>(s_Flag + ValueOff), 4);
        if (current != expectedLocal)
            return false;
        const std::int32_t v = value;
        std::memcpy(reinterpret_cast<void*>(s_Flag + ValueOff), &v, 4);
        return true;
    }

    namespace {
        /* Indice et adresse du drapeau entier hash dans le tableau actif (gabarit : valeur +0x18, hachage +0x1c,
           comme UnlockSharedTower) ; -1 si introuvable ou illisible. */
        int FindSavedS32(std::uint32_t hash, std::uintptr_t& flag) {
            flag = 0;
            PtrArray ints {};
            if (s_Param == 0 || s_ParamOther == 0 || !Read(s_Param + Param_S32Flags, ints) || ints.m_Num <= 0
                || ints.m_Num > 8192 || ints.m_Num > ints.m_Max
                || !coop::game::CanReadMemory(ints.m_Buffer, 8ull * ints.m_Num))
                return -1;
            const auto base = exl::util::GetMainModuleInfo().m_Total.m_Start;
            using GetIndex = std::int32_t (*)(std::uintptr_t, std::uint32_t);
            const int index = reinterpret_cast<GetIndex>(base + TriggerParamGetS32Idx)(s_Param, hash);
            std::uint32_t h = 0;
            if (index < 0 || index >= ints.m_Num || !Read(ints.m_Buffer + 8ull * index, flag) || flag == 0
                || !coop::game::CanReadMemory(flag, 0x20) || !Read(flag + 0x1c, h) || h != hash) {
                flag = 0;
                return -1;
            }
            return index;
        }
    }

    bool ReadSavedS32(std::uint32_t hash, std::int32_t& out) {
        std::uintptr_t flag = 0;
        return FindSavedS32(hash, flag) >= 0 && Read(flag + 0x18, out);
    }

    bool WriteSavedS32(std::uint32_t hash, std::int32_t expected, std::int32_t value) {
        std::uintptr_t flag = 0;
        std::int32_t current = 0;
        const int index = FindSavedS32(hash, flag);
        if (index < 0 || coop::saves::SaveBusy() || !Read(flag + 0x18, current) || current != expected)
            return false;
        return SetSavedS32Value(index, flag, value);
    }

    namespace {
        /* Une ancienne liste de partage a pu marquer le socle utilisé sans télécharger la carte.
           Dans la visite chargée, rendre le socle utilisable et laisser Demo039_0 donner la carte. */
        void RecoverBeastMap(const PtrArray& bools) {
            static std::uint64_t revision = 0;
            static std::uint64_t stableSince = 0;
            static bool checked = false;
            const auto stage = coop::game::ReadLoadedStage();
            const auto now = coop::clock::NowMs();
            if (stage.m_Revision != revision) {
                revision = stage.m_Revision;
                stableSince = now;
                checked = false;
            }
            if (checked || revision == 0)
                return;
            const BeastMap* map = nullptr;
            for (const auto& candidate : BeastMaps)
                if (std::strcmp(candidate.m_Scene, stage.m_Key) == 0)
                    map = &candidate;
            if (map == nullptr) {
                checked = true;
                return;
            }
            if (coop::cutscene::IsEventActive() || coop::saves::SaveBusy() || !BoolIs(bools, Crc32("IsDownloadDemo"), 0)) {
                stableSince = now;
                return;
            }
            if (now - stableSince < 3000)
                return;

            std::uintptr_t flag = 0;
            std::uint8_t used = 0;
            const int index = FindByHash(bools, map->m_DownloadTerminal, flag);
            if (index < 0 || !ReadBoolValue(flag, used))
                return;
            if (used == 1 && BoolIs(bools, map->m_App, 0) && BoolIs(bools, map->m_Cleared, 0)) {
                if (!SetSavedBoolValue(index, flag, false))
                    return;
                s_LastBool[index] = 0;
                Logging.Log("[botw-coop] Beest-kaart : sokkel %08x opnieuw geactiveerd (%s, toepassing afwezig)",
                    map->m_DownloadTerminal, map->m_Scene);
            }
            checked = true;
        }

        /*
         * NOTES 6.17 : compteurs de terminaux restants des Creatures divines (drapeaux entiers sauvegardes, 5 au
         * depart, minimum 0, lus dans GameData). Le jeu les fait descendre de 1 a chaque terminal active (Demo044_0,
         * RemainsTerminalMainFlow) ; l'unite centrale ne lance le combat contre le Fleau que s'il vaut 0. Les
         * terminaux actives chez l'autre arrivent par drapeaux (groupe 2), mais le compteur ne descendait pas : le
         * Fleau n'apparaissait que chez un joueur (essai md4).
         * Relectures Codex et Gemini (premiere version, plus petit des deux compteurs echange par message) : un meme
         * terminal pouvait etre compte deux fois, et deux terminaux actives en meme temps chez les deux n'en
         * comptaient qu'un. Le compteur est donc derive des drapeaux : 5 moins le nombre de terminaux actives.
         * Terminaux comptes : les FldObj_Terminal_A_01 poses sur un DgnObj_RemainsTerminalBody_A de la carte
         * Remains<X>_Static (scratchpad terminal_flags.py ; ceux de Medoh sont les 5 vus en md1). Le terminal de
         * l'entree ne compte pas. L'Ultime epreuve (Counter_TerminalFinalTrial) n'est pas traitee.
         */
        struct BeastTerminals {
            std::uint32_t m_Counter;      /* Counter_Terminal<X> */
            std::uint32_t m_All;          /* Access_AllTerminal<X>, pose par le jeu quand le compteur atteint 0 */
            std::uint32_t m_Terminals[5]; /* MainFieldDungeon_FldObj_Terminal_A_01_<HashId> */
        };
        constexpr BeastTerminals Beasts[] = {
            { Crc32("Counter_TerminalWind"), Crc32("Access_AllTerminalWind"),
                { 0xf12238cd, 0xf89e7227, 0x814048a3, 0x8e1c9b59, 0x522c9804 } },
            { Crc32("Counter_TerminalWater"), Crc32("Access_AllTerminalWater"),
                { 0x1cc64a4e, 0x15da6f8c, 0x7133d21a, 0x41ac752f, 0xba2edb7f } },
            { Crc32("Counter_TerminalFire"), Crc32("Access_AllTerminalFire"),
                { 0x7107eb73, 0x85470cec, 0x3741659e, 0xf23aaae0, 0x38cf0d9d } },
            { Crc32("Counter_TerminalElectric"), Crc32("Access_AllTerminalElectric"),
                { 0xdfd13e6a, 0x8b945625, 0x9f00fbe4, 0xb0cbc802, 0xf32013b7 } },
        };
        constexpr int NumBeasts = 4;
        constexpr std::int32_t TerminalsPerBeast = 5;
        /* Le jeu peut poser le drapeau quelques secondes avant de baisser son compteur. */
        constexpr std::uint64_t TerminalMismatchMs = 30000;
        std::uintptr_t s_CounterFlag[NumBeasts] = {};
        int s_CounterIdx[NumBeasts] = { -1, -1, -1, -1 };
        std::uint64_t s_MismatchSince[NumBeasts] = {};
        std::int32_t s_LastSeen[NumBeasts] = { -1, -1, -1, -1 };
        int s_CounterLogs = 0;

        /*
         * Drapeau entier du compteur k (gabarit : valeur +0x18, hachage +0x1c, comme WM_NumberOfDays) ; 0 sinon.
         * L'adresse gardee n'est reprise que si elle est encore a sa place dans le tableau actif (relecture Gemini :
         * apres un rechargement, une ancienne adresse lisible pouvait encore porter le bon hachage).
         */
        std::uintptr_t CounterFlag(int k) {
            constexpr std::size_t HashOff = 0x1c;
            PtrArray ints {};
            if (s_Param == 0 || !Read(s_Param + Param_S32Flags, ints) || ints.m_Num <= 0 || ints.m_Num > 8192
                || ints.m_Num > ints.m_Max || !coop::game::CanReadMemory(ints.m_Buffer, 8ull * ints.m_Num)) {
                s_CounterFlag[k] = 0;
                s_CounterIdx[k] = -1;
                return 0;
            }
            std::uintptr_t flag = 0;
            std::uint32_t h = 0;
            const int idx = s_CounterIdx[k];
            if (idx >= 0 && idx < ints.m_Num && Read(ints.m_Buffer + 8ull * idx, flag) && flag == s_CounterFlag[k] && flag != 0
                && coop::game::CanReadMemory(flag, 0x20) && Read(flag + HashOff, h) && h == Beasts[k].m_Counter)
                return flag;
            s_CounterFlag[k] = 0;
            s_CounterIdx[k] = -1;
            for (int i = 0; i < ints.m_Num; i++) {
                if (Read(ints.m_Buffer + 8ull * i, flag) && coop::game::CanReadMemory(flag, 0x20) && Read(flag + HashOff, h)
                    && h == Beasts[k].m_Counter) {
                    s_CounterFlag[k] = flag;
                    s_CounterIdx[k] = i;
                    break;
                }
            }
            return s_CounterFlag[k];
        }
    }

    /* Le nombre de terminaux activés est déjà partagé. Enregistre le compteur dérivé dans la sauvegarde locale. */
    void SyncTerminalCounters() {
        static std::uint64_t lastRevision = 0;
        const auto stage = coop::game::ReadLoadedStage();
        const bool busy = stage.m_Revision == 0 || coop::cutscene::IsEventActive() || coop::saves::SaveBusy();
        if (busy || stage.m_Revision != lastRevision) {
            lastRevision = stage.m_Revision;
            std::fill(std::begin(s_MismatchSince), std::end(s_MismatchSince), 0);
        }
        if (busy)
            return;
        const auto now = coop::clock::NowMs();
        for (int k = 0; k < NumBeasts; k++) {
            int active = 0;
            bool known = true;
            for (const std::uint32_t t : Beasts[k].m_Terminals) {
                const int q = Query(t);
                if (q < 0) {
                    known = false;
                    break;
                }
                active += q & 1;
            }
            const std::uintptr_t f = known ? CounterFlag(k) : 0;
            std::int32_t current = -1;
            if (f == 0 || !Read(f + 0x18, current) || current < 0 || current > TerminalsPerBeast) {
                s_MismatchSince[k] = 0;
                continue;
            }
            const std::int32_t target = TerminalsPerBeast - active;
            const int all = target == 0 ? Query(Beasts[k].m_All) : -1;
            const bool missingReady = all >= 0 && (all & 1) == 0;
            if (current == target && !missingReady) {
                s_MismatchSince[k] = 0;
                continue;
            }
            const std::int32_t seen = current * 16 + target;
            if (seen != s_LastSeen[k] || s_MismatchSince[k] == 0) {
                s_LastSeen[k] = seen;
                s_MismatchSince[k] = now;
            }
            if (now - s_MismatchSince[k] < TerminalMismatchMs)
                continue;
            s_MismatchSince[k] = now;
            if (current != target && !SetSavedS32Value(s_CounterIdx[k], f, target))
                continue;
            bool ready = false;
            if (missingReady) {
                PtrArray bools {};
                std::uintptr_t flag = 0;
                if (Read(s_Param + Param_BoolFlags, bools)) {
                    const int index = FindByHash(bools, Beasts[k].m_All, flag);
                    ready = index >= 0 && SetSavedBoolValue(index, flag);
                    if (ready)
                        s_LastBool[index] = 1;
                }
            }
            if (s_CounterLogs++ < 40)
                Logging.Log("[botw-coop] resterende terminals %08x : %d -> %d (%d terminals geactiveerd), opslaanbaar%s",
                    Beasts[k].m_Counter, current, target, active, ready ? ", allemaal actief" : "");
        }
    }

    int Query(std::uint32_t hash) {
        if (s_Param == 0 || !s_LayoutKnown)
            return -2;
        PtrArray bools {};
        if (!Read(s_Param + Param_BoolFlags, bools) || bools.m_Num <= 0 || bools.m_Num > MaxBools
            || !coop::game::CanReadMemory(bools.m_Buffer, 8ull * bools.m_Num))
            return -2;
        std::uintptr_t flag = 0;
        if (FindByHash(bools, hash, flag) < 0)
            return -1;
        std::uint8_t value = 0, props = 0;
        if (!ReadBoolValue(flag, value) || !Read(flag + 0x9, props))
            return -2;
        return (value ? 1 : 0) | (props << 8);
    }

    bool WasMarkedForPartner(std::uint32_t hash) {
        return std::find(std::begin(s_MarkedFilms), std::end(s_MarkedFilms), hash) != std::end(s_MarkedFilms);
    }

    bool MarkFilmSeen(const char* film) {
        PtrArray bools {};
        if (s_Param == 0 || !s_LayoutKnown || !Read(s_Param + Param_BoolFlags, bools) || bools.m_Num <= 0 || bools.m_Num > MaxBools
            || !coop::game::CanReadMemory(bools.m_Buffer, 8ull * bools.m_Num) || coop::saves::SaveBusy())
            return false;
        char name[64];
        std::snprintf(name, sizeof(name), "IsPlayed_%s", film);
        return PutFlag(bools, Crc32(name), true);
    }

    bool SetLocalState(std::uint32_t hash, bool value) {
        if (s_Param == 0 || !s_LayoutKnown)
            return false;
        PtrArray bools {};
        if (!Read(s_Param + Param_BoolFlags, bools) || bools.m_Num <= 0 || bools.m_Num > MaxBools
            || !coop::game::CanReadMemory(bools.m_Buffer, 8ull * bools.m_Num))
            return false;
        std::uintptr_t flag = 0;
        const int idx = FindByHash(bools, hash, flag);
        if (idx < 0 || !coop::game::CanReadMemory(flag + s_ValueOffset, 1))
            return false;
        /* Bit 0 : valeur ; les autres bits de l'octet portent la categorie (NOTES 5.46), gardes. */
        auto* byte = reinterpret_cast<std::uint8_t*>(flag + s_ValueOffset);
        *byte = value ? static_cast<std::uint8_t>(*byte | 1) : static_cast<std::uint8_t>(*byte & ~1);
        s_LastBool[idx] = value ? 1 : 0; /* pas de « drapeau change » pour cette ecriture */
        return true;
    }

    bool IsBeastBoss(std::uint32_t placementId) {
        return std::any_of(std::begin(BeastBosses), std::end(BeastBosses), [&](const auto& boss) { return boss.m_Placement == placementId; });
    }

    bool IsQuestLocalEnemy(std::uint32_t placementId, const char* scene) {
        if (std::binary_search(std::begin(QuestLocalEnemyIds), std::end(QuestLocalEnemyIds), placementId))
            return true;
        for (const auto& boss : BeastBosses)
            if (boss.m_Placement == placementId && std::strcmp(boss.m_Scene, scene) == 0)
                return true;
        /* Bete du Fleau (Enemy_GanonBeast de la plaine) : absente de l'audit (aucun drapeau de quete ne la cree),
           elle passait par le partage generique de position et d'animation. Essai ganon14 : la copie suivie se
           voyait refuser ses propres sequences de points faibles (WeakPoint09On, SufferWait) et etait recalee
           de 52 a 62 m sur une trajectoire scriptee. Comme Ganon : IA locale, rencontre commune, dernier coup
           individuel (encounters.cpp). */
        constexpr std::uint32_t CalamityBeast = 0x9b3e2eff;
        if (placementId == CalamityBeast && std::strcmp(scene, "MainField") == 0)
            return true;
        return false;
    }

    std::uint32_t HashOfBoolIndex(int index) {
        if (s_Param == 0 || !s_LayoutKnown || index < 0)
            return 0;
        PtrArray bools {};
        if (!Read(s_Param + Param_BoolFlags, bools) || bools.m_Num <= 0 || bools.m_Num > MaxBools || index >= bools.m_Num)
            return 0;
        std::uintptr_t flag = 0;
        std::uint32_t hash = 0;
        if (!Read(bools.m_Buffer + 8ull * index, flag) || !Read(flag + s_HashOffset, hash))
            return 0;
        return hash;
    }

    /* "FirstTouchdown" : lu par playerHasLeftPlateau() (worldTimeMgr.cpp), condition d'une lune de sang. */
    int QueryLeftPlateau() {
        const int r = Query(Crc32("FirstTouchdown"));
        return r < 0 ? r : (r & 1);
    }

    bool IsBloodyDay() {
        const int r = Query(Crc32("WM_BloodyDay"));
        return r >= 0 && (r & 1) != 0;
    }

    bool SetBloodyDay(bool on) {
        PtrArray bools {};
        std::uintptr_t flag = 0;
        if (s_Param == 0 || s_ParamOther == 0 || !s_LayoutKnown || !Read(s_Param + Param_BoolFlags, bools) || bools.m_Num <= 0
            || bools.m_Num > MaxBools || !coop::game::CanReadMemory(bools.m_Buffer, 8ull * bools.m_Num))
            return false;
        const int index = FindByHash(bools, Crc32("WM_BloodyDay"), flag);
        if (index < 0 || !SetSavedBoolValue(index, flag, on))
            return false;
        s_LastBool[index] = on ? 1 : 0;
        return true;
    }

    int CountMoonFlags() {
        PtrArray bools {};
        if (s_Param == 0 || !s_LayoutKnown || !Read(s_Param + Param_BoolFlags, bools) || bools.m_Num <= 0
            || bools.m_Num > MaxBools || !coop::game::CanReadMemory(bools.m_Buffer, 8ull * bools.m_Num))
            return 0;
        int count = 0;
        for (int i = 0; i < bools.m_Num; i++) {
            std::uintptr_t flag = 0;
            std::uint8_t value = 0;
            count += Read(bools.m_Buffer + 8ull * i, flag) && ReadBoolValue(flag, value) && value == 1 && IsBloodMoonFlag(flag) ? 1 : 0;
        }
        return count;
    }

    void OnFrame() {
        s_Frames++;
        /* Echanges (drapeaux recus, resynchronisation) toutes les 15 images (2 fois par seconde a
           30 img/s). La relecture des booleens est etalee sur 30 images (ScanFrames, plus bas),
           1/30 de la liste par image : relue d'un bloc, elle faisait des pics de 13 a 46 ms (mesure du 2026-11-14). */
        const bool exchange = s_Frames % 15 == 0;
        if (!coop::game::IsWorldReady()) {
            /* Voor alles wat hieronder te vroeg kan stoppen : na het laden zijn de vlaggen die van deze spelstand. */
            coop::saves::KorokMark(s_KorokLoad);
            for (auto& ready : coop::korok_reset::g_Ready)
                ready.store(0, std::memory_order_release);
        }

        if (!coop::game::IsWorldReady())
            s_ProgressFrames = 0;

        const auto base = exl::util::GetMainModuleInfo().m_Total.m_Start;
        std::uintptr_t mgr = 0;
        if (!Read(base + ManagerInstancePtr, mgr) || mgr == 0)
            return;

#ifdef COOP_FLAG_DIAG
        if (s_Frames % 900 == 0)
            FindParam(mgr);
#endif
        if (s_Param == 0) {
            if (s_Frames % 300 != 0)
                return;
            s_Param = FindParam(mgr);
            if (s_Param == 0)
                return;
        }

        PtrArray bools {};
        if (!Read(s_Param + Param_BoolFlags, bools) || bools.m_Num <= 0 || bools.m_Num > MaxBools
            || !coop::game::CanReadMemory(bools.m_Buffer, 8ull * bools.m_Num)) {
            s_Param = 0; /* tampon remplace (chargement de sauvegarde) : on recherchera */
            s_ProgressFrames = 0;
            s_HaveSnapshot = false;
            s_ScanPos = s_PassChanged = 0;
            return;
        }

        if (!s_LayoutKnown) {
            s_LayoutKnown = MeasureLayout(bools);
            if (!s_LayoutKnown) {
                s_Param = 0;
                s_ScanPos = s_PassChanged = 0;
                return;
            }
        }

        /*
         * Hors jeu (ecran-titre, chargement) les drapeaux sont ceux d'un etat que le
         * chargement de la sauvegarde va ecraser (mesure, essai c3 : un drapeau recu a
         * l'ecran-titre repasse a 0 au chargement). On ne partage donc rien et on
         * n'applique rien tant que le joueur n'est pas en jeu ; l'etat complet est
         * echange avec le serveur a l'entree en jeu (net_probe.cpp).
         */
        /* Monde pret (acteur du joueur actif dans la liste) : faux aussi pendant le
           rechargement qui suit un Game Over, ou le jeu remet des drapeaux a 0 puis a 1
           (mesure, essai a2) ; sans cela ils etaient classes « qui basculent ». */
        const bool inGame = coop::game::IsWorldReady();
#ifdef COOP_TEST_FLAGVALUES
        /* Essai : histogramme des octets de valeur (+0xb) de tous les drapeaux booleens, une fois en jeu. */
        static int s_ValueDumpFrames = 0;
        if (inGame && s_HaveSnapshot && ++s_ValueDumpFrames == 300) {
            int histo[256] = {};
            int listed = 0;
            for (int i = 0; i < bools.m_Num; i++) {
                std::uintptr_t flag = 0;
                std::uint8_t v = 0, props = 0;
                std::uint32_t hash = 0;
                if (!Read(bools.m_Buffer + 8ull * i, flag) || !Read(flag + s_ValueOffset, v))
                    continue;
                histo[v]++;
                if (v > 1 && listed++ < 25) {
                    Read(flag + s_HashOffset, hash);
                    Read(flag + 0x9, props);
                    std::uint8_t raw[0x10] = {};
                    for (int k = 0; k < 0x10; k++)
                        Read(flag + k, raw[k]);
                    Logging.Log("[botw-coop] test waarden : nr.%d hash=%08x waarde=%d eigenschappen=0x%x bytes 8..f = %02x %02x %02x %02x %02x %02x %02x %02x",
                        i, hash, v, props, raw[8], raw[9], raw[10], raw[11], raw[12], raw[13], raw[14], raw[15]);
                }
            }
            for (int v = 0; v < 256; v++)
                if (histo[v] != 0)
                    Logging.Log("[botw-coop] test waarden : waardebyte %d -> %d vlaggen", v, histo[v]);
        }
#endif
        static coop::game::WorldState previousTowerClock {};
        if (!inGame) {
            s_TowersWaitingForMap = 0; /* Le relais renverra l'etat apres le chargement. */
            previousTowerClock = {};
            Change dropped {};
            while (g_Incoming.Pop(dropped)) { }
            s_DoneByPartner[DoneKorok] = s_DoneByPartner[DoneShrine] = 0; /* na het laden komen ze opnieuw */
            if (s_WasInGame || s_Frames % 900 == 0)
                std::memset(s_Toggles, 0, sizeof(s_Toggles));
            s_ResyncCursor = -1;
            s_QuestWaitCount = 0;
            s_RelicWanted = 0; /* na het laden stuurt de server alles opnieuw */
            std::fill(std::begin(s_RelicRefused), std::end(s_RelicRefused), false);
            s_RewardWaitCount = 0;
            s_WaitFull = false;
        }
        s_WasInGame = inGame;
        if (inGame && s_ProgressFrames < ProgressAfter && ++s_ProgressFrames == ProgressAfter) {
            /* Een keer alles tegelijk, vlak na het laadscherm : pas daarna mag er iets gedeeld worden. */
            s_Progress = { CountReal(bools), 0 };
            for (int i = 0; i < bools.m_Num; i++) {
                std::uintptr_t flag = 0;
                std::uint8_t value = 0;
                s_Progress.m_Flags += Read(bools.m_Buffer + 8ull * i, flag) && ReadBoolValue(flag, value) && value == 1;
            }
        }
        if (!inGame && s_Frames % 5 == 0)
            RepairTerminalsLoading(bools);

        if (inGame && s_Frames % 15 == 14)
            coop::game::ReadWorld(previousTowerClock);

        if (exchange) {
            /*
             * Garde de la paravoile (idee reprise de botw-coop, README « Shared progress ») : tant que
             * le joueur n'a pas la paravoile (IsGet_PlayerStole2, nom du catalogue GameData), la
             * progression recue (groupe 1) attend : les sanctuaires du plateau donnent les runes, et
             * les marquer termines ferait avancer la quete du vieil homme sans elles.
             */
            static constexpr std::uint32_t ParagliderHash = Crc32("IsGet_PlayerStole2");
            static int s_HeldProgress = 0;
            static bool s_FirstTowerPending = false;
            std::uintptr_t glider = 0;
            std::uint8_t hasGlider = 0;
            const int gliderIdx = FindByHash(bools, ParagliderHash, glider);
            if (gliderIdx < 0 || !ReadBoolValue(glider, hasGlider))
                hasGlider = 0;
#ifdef COOP_TEST_LEFT_PLATEAU
            /* Essai : pose FirstTouchdown (plateau quitte, condition d'une lune de sang, worldTimeMgr.cpp)
               une fois en jeu, pour verifier une vraie lune de sang chez les deux joueurs. */
            {
                static bool s_LeftDone = false;
                std::uintptr_t ft = 0;
                std::uint8_t v = 0;
                if (!s_LeftDone && inGame && s_HaveSnapshot && FindByHash(bools, Crc32("FirstTouchdown"), ft) >= 0 && ReadBoolValue(ft, v)) {
                    s_LeftDone = true;
                    if (v == 0)
                        SetBoolValue(ft);
                    Logging.Log("[botw-coop] test bloedmaan : FirstTouchdown %d -> 1", v);
                }
            }
#endif
#ifdef COOP_TEST_GLIDER_AFTER
            /* Essai : la paravoile est posee ici apres N echanges en jeu (comme si le joueur l'avait recue),
               pour verifier que la progression mise en attente est ensuite appliquee. */
            {
                static int s_GliderCountdown = COOP_TEST_GLIDER_AFTER;
                if (gliderIdx >= 0 && hasGlider == 0 && inGame && s_HaveSnapshot && --s_GliderCountdown == 0) {
                    SetBoolValue(glider);
                    ReadBoolValue(glider, hasGlider);
                    std::uint8_t raw = 0;
                    Read(glider + s_ValueOffset, raw);
                    Logging.Log("[botw-coop] test zweefdoek : IsGet_PlayerStole2 gezet (byte %d), %d vlaggen in de wacht", raw, s_HeldProgress);
                }
            }
#endif
#ifdef COOP_TEST_SETLOCAL
            /* Essai : le joueur 1 pose lui-meme ce drapeau (hachage) apres 80 s en jeu, comme le jeu le ferait,
               pour verifier que le releve des changements l'envoie (drapeau a categorie : octet pair -> impair). */
            {
#ifndef COOP_TEST_SETLOCAL_AFTER
#define COOP_TEST_SETLOCAL_AFTER 160 /* echanges, 2 par seconde */
#endif
                static int s_SetCountdown = COOP_TEST_SETLOCAL_AFTER;
#ifdef COOP_TEST_SETLOCAL_ALL
                /* -DCOOP_TEST_SETLOCAL_ALL : chaque joueur pose les drapeaux (essai rt7 : appli de la Creature chez les deux). */
                const bool setter = true;
#else
                const bool setter = coop::session::g_LocalId == 1;
#endif
                if (inGame && s_HaveSnapshot && setter && s_SetCountdown > 0 && --s_SetCountdown == 0) {
                    /* -DCOOP_TEST_SETLOCAL2=0x... : un second drapeau pose en meme temps (essai cp2 : les deux
                       noms d'un camp, avec et sans zero devant). */
#if defined(COOP_TEST_SETLOCAL_LIST)
                    /* -DCOOP_TEST_SETLOCAL_LIST=0x..,0x.. : liste en plus (essai rb5 : les 5 terminaux de Vah Medoh). */
                    const std::uint32_t hashes[] = { static_cast<std::uint32_t>(COOP_TEST_SETLOCAL), COOP_TEST_SETLOCAL_LIST };
#elif defined(COOP_TEST_SETLOCAL2)
                    const std::uint32_t hashes[] = { static_cast<std::uint32_t>(COOP_TEST_SETLOCAL), static_cast<std::uint32_t>(COOP_TEST_SETLOCAL2) };
#else
                    const std::uint32_t hashes[] = { static_cast<std::uint32_t>(COOP_TEST_SETLOCAL) };
#endif
                    for (const std::uint32_t hash : hashes) {
                        std::uintptr_t f = 0;
                        const int i = FindByHash(bools, hash, f);
                        std::uint8_t before = 0xff, after = 0xff;
                        if (i >= 0) {
                            Read(f + s_ValueOffset, before);
                            if (!SetSavedBoolValue(i, f)) /* beide buffers : ook koppelingen in de wereld lezen hem dan */
                                SetBoolValue(f);
                            Read(f + s_ValueOffset, after);
                        }
                        Logging.Log("[botw-coop] test lokale vlag : hash=%08x index %d, byte %d -> %d",
                            static_cast<unsigned>(hash), i, before, after);
                    }
#ifdef COOP_TEST_CLEARLOCAL
                    /* -DCOOP_TEST_CLEARLOCAL=0x..,0x.. : drapeaux remis a 0 en meme temps (essai md3 : Appear_PGanonWind et
                       Appear_PGanonAgain, poses par l'outil en rb1/rb2 et gardes par la sauvegarde d'essai). */
                    const std::uint32_t clearHashes[] = { COOP_TEST_CLEARLOCAL };
                    for (const std::uint32_t hash : clearHashes) {
                        std::uintptr_t f = 0;
                        const int i = FindByHash(bools, hash, f);
                        std::uint8_t before = 0xff, after = 0xff;
                        if (i >= 0) {
                            Read(f + s_ValueOffset, before);
                            *reinterpret_cast<std::uint8_t*>(f + s_ValueOffset) &= static_cast<std::uint8_t>(~1u);
                            Read(f + s_ValueOffset, after);
                        }
                        Logging.Log("[botw-coop] test lokale vlag teruggezet op 0 : hash=%08x index %d, byte %d -> %d",
                            static_cast<unsigned>(hash), i, before, after);
                    }
#endif
#ifdef COOP_TEST_SETINT
                    /* -DCOOP_TEST_SETINT=0x... -DCOOP_TEST_SETINT_VALUE=n : drapeau entier pose en meme temps (essai rb4 :
                       Counter_TerminalWind, lu par l'evenement Demo044_0 pour lancer le combat contre le Fleau).
                       Gabarit des drapeaux entiers : valeur +0x18, hachage +0x1c (SetNumberOfDaysFlag). */
                    {
                        PtrArray ints {};
                        std::uintptr_t found = 0;
                        if (Read(s_Param + Param_S32Flags, ints) && ints.m_Num > 0 && ints.m_Num <= 8192
                            && coop::game::CanReadMemory(ints.m_Buffer, 8ull * ints.m_Num))
                            for (int k = 0; k < ints.m_Num && found == 0; k++) {
                                std::uintptr_t fl = 0;
                                std::uint32_t h = 0;
                                if (Read(ints.m_Buffer + 8ull * k, fl) && coop::game::CanReadMemory(fl, 0x20) && Read(fl + 0x1c, h)
                                    && h == static_cast<std::uint32_t>(COOP_TEST_SETINT))
                                    found = fl;
                            }
                        std::int32_t before = -9999;
                        if (found != 0) {
                            Read(found + 0x18, before);
                            const std::int32_t v = COOP_TEST_SETINT_VALUE;
                            std::memcpy(reinterpret_cast<void*>(found + 0x18), &v, 4);
                        }
                        Logging.Log("[botw-coop] test gehele vlag : hash=%08x %s, %d -> %d", static_cast<unsigned>(COOP_TEST_SETINT),
                            found != 0 ? "gevonden" : "NIET GEVONDEN", before, static_cast<int>(COOP_TEST_SETINT_VALUE));
                    }
#endif
                }
            }
#endif
            if (hasGlider == 1 && s_HeldProgress > 0 && inGame && s_HaveSnapshot) {
                Logging.Log("[botw-coop] vlaggen : zweefdoek gekregen, %d voortgangsvlaggen in de wacht gezet : status opnieuw gevraagd", s_HeldProgress);
                s_HeldProgress = 0;
                g_StateRequested.store(true);
            }

            bool deferTravelPoint = false;
            if (s_HaveSnapshot && inGame && hasGlider == 1 && coop::game::IsMapScreenActive()) {
                /* L'ecran de carte garde son etat apres fermeture. Un pas normal de
                   l'horloge prouve que la simulation a repris. Les sauts d'heure et
                   les rattrapages du minuteur par le relais ne comptent pas. */
                coop::game::WorldState world {};
                const bool sameClock = coop::game::ReadWorld(world)
                    && world.m_TimeMgr == previousTowerClock.m_TimeMgr;
                const float timeDelta = world.m_Time - previousTowerClock.m_Time;
                const float moonDelta = world.m_BloodMoonTimer - previousTowerClock.m_BloodMoonTimer;
                deferTravelPoint = !sameClock
                    || !((timeDelta > 0.0f && timeDelta < 1.0f) || (moonDelta > 0.0f && moonDelta < 1.0f));
            }
            if (s_HaveSnapshot && inGame && hasGlider == 1 && !deferTravelPoint && s_TowersWaitingForMap != 0) {
                for (unsigned i = 0; i < sizeof(Towers) / sizeof(Towers[0]); ++i) {
                    if ((s_TowersWaitingForMap & (1u << i)) != 0)
                        UnlockSharedTower(Towers[i].m_Activation, false);
                }
            }

            /* Drapeaux recus de l'autre joueur : mise a 1 seulement, jamais de remise a 0. */
            const auto stageNow = coop::game::ReadLoadedStage();
            Change replay[std::size(BeastMaps)] {};
            int replayCount = 0;
            if (s_HaveSnapshot && inGame && stageNow.m_Revision != 0)
                for (int b = 0; b < static_cast<int>(std::size(BeastMaps)); b++)
                    if (s_HeldClear[b] != 0 && std::strcmp(stageNow.m_Key, BeastMaps[b].m_Scene) != 0) {
                        Logging.Log("[botw-coop] drapeau recu : liberation %08x appliquee a la sortie de %s",
                            s_HeldClear[b], BeastMaps[b].m_Scene);
                        replay[replayCount++] = Change { s_HeldClear[b], Change_Set };
                        s_HeldClear[b] = 0;
                    }
            Change in {};
            const bool questQuiet = !coop::cutscene::IsEventActive() && !coop::saves::SaveBusy();
            int questTake = questQuiet ? s_QuestWaitCount : 0;
            const auto quietNow = coop::clock::NowMs();
            if (!questQuiet)
                s_EventMs = quietNow;
            const bool rewardQuiet = questQuiet && quietNow - s_EventMs >= RewardQuietMs && !coop::game::IsPouchTemporary()
                && (coop::game::PauseReasons() & coop::game::PauseMenu) == 0; /* het menu wijst naar de voorwerpen in de tas */
            if (s_HaveSnapshot && inGame) {
                IndexKoroks(bools);
                ResetKoroks(bools, rewardQuiet);
                ResetLeftovers(bools, questQuiet);
                SyncFountains(bools, questQuiet);
                if (questQuiet)
                    PostRelicNews(quietNow);
#ifdef COOP_TEST_KIT
                /* Proef : zet het verhaal van de vier Beesten in deze testwereld terug, zodat te zien is wat er van de partner overgenomen wordt. */
                static bool s_TestWas = false;
                if (const bool test = g_TestRelicOpen.load(std::memory_order_relaxed); test != s_TestWas) {
                    s_TestWas = test;
                    s_RelicWanted = 0;
                    if (test) {
                        for (const auto& row : relic_steps::Rows) {
                            for (const auto& p : row.m_Puts)
                                if (p.m_Hash != 0 && p.m_Value)
                                    PutFlag(bools, p.m_Hash, false);
                            PutFlag(bools, row.m_Step, false);
                        }
                    }
                }
#endif
                if (stageNow.m_Revision != 0) {
                    ApplyRelicSteps(bools, rewardQuiet);
                    if (rewardQuiet)
                        SeatFreedBeasts(bools, stageNow.m_Key, quietNow);
                }
                if (rewardQuiet) {
                    PostRewards();
                    SyncKorokNumber();
                }
            }
            int rewardTake = rewardQuiet ? s_RewardWaitCount : 0;
            NearKoroks nearKoroks { {}, {}, {}, -1 }; /* pas gezocht als er een Koroksvlag wacht */
            std::uint32_t later[std::size(nearKoroks.m_Flags)];
            int laterCount = 0;
            if (s_WaitFull && rewardQuiet && s_QuestWaitCount == 0 && s_RewardWaitCount == 0 && quietNow >= s_RewardRetryMs) {
                s_WaitFull = false;
                g_StateRequested.store(true);
            }
            for (int n = 0; n < 256 && s_HaveSnapshot && inGame
                    && (n < replayCount ? (in = replay[n], true)
                        : questTake > 0 ? (in = Change { s_QuestWait[--questTake], Change_Set }, s_QuestWaitCount--, true)
                        : rewardTake > 0 ? (in = Change { s_RewardWait[--rewardTake], Change_Set }, s_RewardWaitCount--, true)
                        : g_Incoming.Pop(in)); n++) {
                if (in.m_From > 0 && in.m_Value == Change_Set)
                    s_RelicNews.See(in.m_Hash, in.m_From, quietNow, [&](std::uint32_t hash) { return !BoolIs(bools, hash, 0); });
                if (n >= replayCount && in.m_Value == Change_Set) {
                    const int b = ClearedBeastIndex(in.m_Hash);
                    if (b >= 0 && stageNow.m_Revision != 0 && std::strcmp(stageNow.m_Key, BeastMaps[b].m_Scene) == 0) {
                        if (s_HeldClear[b] == 0)
                            Logging.Log("[botw-coop] drapeau recu : liberation %08x mise en attente (joueur dans %s)",
                                in.m_Hash, BeastMaps[b].m_Scene);
                        s_HeldClear[b] = in.m_Hash;
                        continue;
                    }
                }
                std::uintptr_t flag = 0;
                const int idx = FindByHash(bools, in.m_Hash, flag);
                std::uint8_t cur = 0xff;
                if (idx < 0 || in.m_Value != 1 || !ReadBoolValue(flag, cur) || !Shareable(flag, idx, in.m_Hash)) {
                    static int s_SkipLogs = 0;
                    std::uint8_t props = 0;
                    if (idx >= 0)
                        Read(flag + 0x9, props);
                    if (s_SkipLogs++ < 20)
                        Logging.Log("[botw-coop] vlag ontvangen : hash=%08x genegeerd (index %d, waarde hier %d, groep %d, eigenschappen 0x%x, schakelaar %d)",
                            in.m_Hash, idx, cur, coop::config::SyncFlagGroup(in.m_Hash), props,
                            idx >= 0 && idx < MaxBools ? s_Toggles[idx] : -1);
                    continue;
                }
                if (in.m_Saved && !in.m_Live && Regrows(in.m_Hash))
                    continue; /* bewaard door een oudere versie : het kan hier allang terug zijn */
                if (hasGlider != 1 && in.m_Hash == FirstTowerActivation) {
                    s_FirstTowerPending = true;
                    continue;
                }
                if (hasGlider != 1 && coop::config::SyncFlagGroup(in.m_Hash) == 1) {
                    if (cur == 0 && s_HeldProgress++ < 5)
                        Logging.Log("[botw-coop] vlag ontvangen : hash=%08x in de wacht gezet (geen zweefdoek)", in.m_Hash);
                    continue;
                }
                if (const int beast = BeastOfFlag(in.m_Hash); beast >= 0 && !BeastStarted(bools, beast))
                    continue; /* RepairTerminals vraagt de stand opnieuw zodra de quest van dit Beest loopt */
                const bool quest = coop::config::SyncFlagGroup(in.m_Hash) == GroupQuest;
                if (quest && hasGlider != 1) {
                    /* Het Grote Plateau doet ieder zelf : FindDungeon_Activated haalt de plek weg waar de oude man begint te
                       praten, en FindDungeon_AllClear de oude man zelf. Zonder die gesprekken komt de zweefdoek er nooit. */
                    if (cur == 0 && s_HeldProgress++ < 5)
                        Logging.Log("[botw-coop] vlag ontvangen : queststap %08x in de wacht gezet (geen zweefdoek)", in.m_Hash);
                    continue;
                }
                /* Tussenstap van een Beest : samen met de vlaggen die erbij horen (ApplyRelicSteps), nooit los. */
                if (const int row = quest ? relic_steps::RowOf(in.m_Hash) : -1; row >= 0) {
                    if (cur == 0)
                        s_RelicWanted |= 1u << row;
                    continue;
                }
                if (quest && cur == 0 && relic_steps::IsAlone(in.m_Hash) && !RelicWhole(bools, 1))
                    continue;
                if ((quest || IsFountain(in.m_Hash)) && cur == 0 && !questQuiet) {
                    Hold(s_QuestWait, s_QuestWaitCount, in.m_Hash);
                    continue;
                }
                if (cur == 0 && HasReward(in.m_Hash)) {
                    if (InShrineOf(in.m_Hash, stageNow.m_Key)) {
                        Logging.Log("[botw-coop] vlag ontvangen : %08x is de schrijn waar we zelf in zijn, wacht tot we eruit zijn", in.m_Hash);
                        continue;   /* de server stuurt hem opnieuw zodra de volgende kaart geladen is */
                    }
                    if (!rewardQuiet) {
                        Hold(s_RewardWait, s_RewardWaitCount, in.m_Hash);
                        continue;
                    }
                    if (stageNow.m_Revision == 0) { /* welke kaart weten we even niet : dit kan onze eigen schrijn zijn */
                        s_WaitFull = true;
                        s_RewardRetryMs = quietNow + RewardRetryMs;
                        continue;
                    }
                    if (coop::config::SyncFlagGroup(in.m_Hash) == GroupKorok && KorokIsNear(in.m_Hash, nearKoroks)) {
                        static std::uint32_t s_Told = 0;
                        if (s_Told != in.m_Hash)
                            Logging.Log("[botw-coop] beloning : Korok %08x van de partner staat bij ons in de buurt, wacht even of wij hem zelf doen", in.m_Hash);
                        s_Told = in.m_Hash;
                        bool listed = false;
                        for (int i = 0; i < laterCount; i++)
                            listed |= later[i] == in.m_Hash;
                        if (!listed && laterCount < static_cast<int>(std::size(later)))
                            later[laterCount++] = in.m_Hash; /* na de lus terug in de wachtrij : die wordt nu leeggehaald */
                        continue;
                    }
                }
                if (cur == 1) {
                    /* Reprise d'une sauvegarde qui a deja recu la carte sans le point de voyage. */
                    UnlockSharedTower(in.m_Hash, deferTravelPoint);
                    continue;
                }
                if (!SetSavedBoolValue(idx, flag)) {
                    Logging.Log("[botw-coop] vlag ontvangen : hash=%08x geweigerd door het spel", in.m_Hash);
                    continue;
                }
                if (!GiveReward(bools, in.m_Hash)) {
                    /* Vlag en beloning horen bij elkaar : allebei of geen van beide, straks opnieuw van de server. */
                    SetSavedBoolValue(idx, flag, false);
                    s_LastBool[idx] = 0;
                    s_WaitFull = true;
                    s_RewardRetryMs = quietNow + RewardRetryMs;
                    continue;
                }
                s_LastBool[idx] = 1; /* pas de renvoi */
                coop::objects::OnRemoteFlagSet(in.m_Hash, in.m_Saved); /* objet de carte deja charge ? */
                UnlockSharedTower(in.m_Hash, deferTravelPoint);
                if (quest) {
                    coop::quest_share::OnRemoteStep(in.m_Hash);
                    static int s_QuestLogs = 0;
                    if (s_QuestLogs++ < 400)
                        Logging.Log("[botw-coop] quest : stap %08x van de partner hier ook gezet", in.m_Hash);
                }
                s_Applied++;
                if (s_Applied <= 60) {
                    std::uint8_t raw = 0;
                    Read(flag + s_ValueOffset, raw);
                    Logging.Log("[botw-coop] vlag ontvangen : nr.%d hash=%08x op 1 gezet (byte %d : categorie %d behouden)", idx, in.m_Hash, raw, raw >> 1);
                }
            }

            for (int i = 0; i < laterCount; i++)
                Hold(s_RewardWait, s_RewardWaitCount, later[i]);

            if (s_FirstTowerPending && s_HaveSnapshot && inGame && CompleteSharedFirstTower(bools))
                s_FirstTowerPending = false;

            /* Resynchronisation : on renvoie par tranches tous les drapeaux partages deja a 1. */
            if (s_HaveSnapshot && inGame && g_ResyncRequested.exchange(false))
                s_ResyncCursor = 0;
            if (s_ResyncCursor >= 0 && s_HaveSnapshot) {
                int pushed = 0;
                while (s_ResyncCursor < bools.m_Num && pushed < 400) {
                    const int i = s_ResyncCursor++;
                    if (s_LastBool[i] != 1)
                        continue;
                    std::uintptr_t flag = 0;
                    std::uint32_t hash = 0;
                    if (!Read(bools.m_Buffer + 8ull * i, flag) || !Read(flag + s_HashOffset, hash) || !Shareable(flag, i, hash)
                        || Regrows(hash))
                        continue;
                    if (!g_Outgoing.Push({ hash, IsBloodMoonFlag(flag) ? Change_MoonSet : Change_Set })) {
                        s_ResyncCursor--; /* file pleine : on reprendra a la prochaine passe */
                        break;
                    }
                    pushed++;
                    s_Sent++;
                }
                if (s_ResyncCursor >= bools.m_Num) {
                    s_ResyncCursor = -1;
                    g_ResyncDone.store(true, std::memory_order_release);
                    Logging.Log("[botw-coop] vlaggen : hersynchronisatie verzonden (totaal verzonden %lu, ontvangen toegepast %lu, verloren %lu)",
                        s_Sent, s_Applied, s_Dropped);
                }
            }
            if (s_HaveSnapshot && inGame) {
                RecoverBeastMap(bools);
                SyncTerminalCounters();
                RepairTerminals(bools);
            }
        }

        /* Relecture complete en 30 images (1 s a 30 img/s) : ~0,18 ms par image au lieu de ~0,36 en 15 images
           (mesure pf6, NOTES 5.48) ; un drapeau pose part en 1 s au plus. */
        constexpr int ScanFrames = 30;
        const int chunk = (bools.m_Num + ScanFrames - 1) / ScanFrames;
        const int from = s_ScanPos < bools.m_Num ? s_ScanPos : 0;
        const int to = from + chunk < bools.m_Num ? from + chunk : bools.m_Num;
        int& changed = s_PassChanged;
        std::uintptr_t readable = 0, readableEnd = 0; /* honderden vlaggen per beeld, naast elkaar in het geheugen : niet elk apart navragen */
        for (int i = from; i < to; i++) {
            std::uintptr_t flag;
            std::memcpy(&flag, reinterpret_cast<const void*>(bools.m_Buffer + 8ull * i), 8);
            const std::uintptr_t at = flag + s_ValueOffset;
            if ((at < readable || at >= readableEnd) && !coop::game::ReadableRange(at, 1, readable, readableEnd)) {
                readable = readableEnd = 0;
                continue;
            }
            const std::uint8_t value = *reinterpret_cast<const std::uint8_t*>(at) & 1;
            if (s_HaveSnapshot && inGame && i < s_NumBools && s_LastBool[i] != value) {
                std::uint32_t hash = 0;
                Read(flag + s_HashOffset, hash);
                /* Drapeau remis a zero par le jeu a chaque lune de sang (ennemis tues...) :
                   son retour a 0 est un evenement du monde, pas un etat qui bascule. */
                const bool moon = IsBloodMoonFlag(flag);
                bool unset = false;
                if (s_LastBool[i] == 1 && value == 0) {
                    const bool clearing = moon && coop::moon_sync::Clearing(); /* dan meldt moon_sync.cpp het in een keer */
                    if (moon && !clearing)
                        coop::enemy_life::OnBloodMoon();
                    if (moon && !clearing && Shareable(flag, i, hash)) {
                        unset = g_Outgoing.Push({ hash, Change_MoonReset });
                        s_Dropped += !unset;
                    } else if (!moon && !Regrows(hash)) {
                        s_Toggles[i] = 1;
                    }
                }
                const bool share = s_LastBool[i] == 0 && value == 1 && Shareable(flag, i, hash);
                if (s_LastBool[i] == 0 && value == 1 && coop::config::SyncFlagGroup(hash) == 4) {
                    coop::item_share::OnChestOpened(hash);
                    coop::quest_share::OnChestOpened();
                }
                if (s_LastBool[i] == 0 && value == 1 && coop::config::SyncFlagGroup(hash) == GroupQuest && Shareable(flag, i, hash)) {
                    coop::quest_share::OnLocalStep(hash);
                    Logging.Log("[botw-coop] quest : stap %08x hier gezet, ook voor de partner", hash);
                }
                if (s_LastBool[i] == 0 && value == 1)
                    coop::cutscene::OnFlagSet(hash);
                if (share) {
                    if (coop::config::g_ShareRewards && coop::config::SyncFlagGroup(hash) == GroupKorok)
                        s_DoneHere[DoneKorok]++;
                    else if (coop::config::g_ShareRewards && IsShrineCleared(hash))
                        s_DoneHere[DoneShrine]++;
                    if (g_Outgoing.Push({ hash, moon ? Change_MoonSet : Regrows(hash) ? Change_Live : Change_Set }))
                        s_Sent++;
                    else
                        s_Dropped++;
                }
                if (changed < 40)
                    Logging.Log("[botw-coop] vlag veranderd : nr.%d hash=%08x %u -> %u%s", i, hash, s_LastBool[i], value,
                        share ? (moon ? " (verzonden, bloedmaan)" : " (verzonden)") : unset ? " (reset gemeld)" : "");
                changed++;
            }
            s_LastBool[i] = value;
        }
        s_ScanPos = to;
        if (to < bools.m_Num)
            return; /* passe pas finie : la suite a l'image suivante */
        s_ScanPos = 0;
        coop::moon_sync::OnFlagsRead();
        if (!s_HaveSnapshot || s_NumBools != bools.m_Num) {
            int ones = 0, others = 0;
            for (int i = 0; i < bools.m_Num; i++) {
                ones += s_LastBool[i] == 1;
                others += s_LastBool[i] > 1;
            }
            std::uintptr_t f0 = 0;
            std::uint64_t w[3] = {};
            if (Read(bools.m_Buffer, f0) && coop::game::CanReadMemory(f0, 0x18))
                std::memcpy(w, reinterpret_cast<const void*>(f0), 0x18);
            Logging.Log("[botw-coop] vlaggen : momentopname van %d booleans genomen (%d op 1, %d niet 0 en niet 1) ; vlag 0 : %016lx %016lx %016lx",
                bools.m_Num, ones, others, w[0], w[1], w[2]);
        }
        else if (changed > 40)
            Logging.Log("[botw-coop] vlaggen : %d veranderingen in deze ronde (40 gelogd)", changed);
        s_NumBools = bools.m_Num;
        s_HaveSnapshot = true;
        s_PassChanged = 0;
        if (s_ProgressFrames == ProgressAfter) {
            int ones = 0;
            for (int i = 0; i < bools.m_Num; i++)
                ones += s_LastBool[i] == 1;
            s_Progress = { CountReal(bools), ones };
        }
    }

    bool ReadProgress(world_rules::Progress& out) {
        out = s_Progress;
        return s_ProgressFrames == ProgressAfter;
    }

    /* Startpakket (gear.cpp) : kampioenkrachten, paraglider, 30 harten, 3 staminawielen. Fil du jeu. */
    bool ApplyStarterKitFlags() {
        if (s_Param == 0 || s_ParamOther == 0 || !s_LayoutKnown || coop::saves::SaveBusy())
            return false;
        PtrArray bools {};
        if (!Read(s_Param + Param_BoolFlags, bools) || bools.m_Num <= 0 || bools.m_Num > MaxBools
            || !coop::game::CanReadMemory(bools.m_Buffer, 8ull * bools.m_Num))
            return false;
        static const char* const names[] = {
            "Clear_RemainsWind", "Clear_RemainsWater", "Clear_RemainsFire", "Clear_RemainsElectric",
            "IsPlayed_Demo119_0", "IsPlayed_Demo116_0", "IsPlayed_Demo122_0", "IsPlayed_Demo125_0",
            "IsGet_PlayerStole2",
            /* Sheikah-plaat, runen en motor : het runenmenu kijkt naar deze vlaggen (speltest 21-12-2026 : alle runen en
               de motor in het menu en bruikbaar). De download-scenes van de testbouw slaan een rune die al aan staat over. */
            "IsGet_Obj_DRStone_Get", "IsGet_Obj_Magnetglove", "IsGet_Obj_StopTimer", "IsGet_Obj_IceMaker",
            "IsGet_Obj_RemoteBomb", "IsGet_Obj_RemoteBombBall", "IsGet_Obj_RemoteBombCube", "IsGet_Obj_Camera",
            /* Motor (DLC 2) : alleen als de vlag bestaat. */
            "IsGet_Obj_Motorcycle",
        };
        for (const char* n : names) {
            std::uintptr_t flag = 0;
            const int idx = FindByHash(bools, Crc32(n), flag);
            std::uint8_t before = 0;
            const bool known = idx >= 0 && ReadBoolValue(flag, before);
            const bool ok = idx >= 0 && SetSavedBoolValue(idx, flag, true);
            if (ok)
                s_LastBool[idx] = 1;
            /* Oude waarde in het log : zo kan het startpakket later met de hand worden teruggedraaid. */
            Logging.Log("[botw-coop] startpakket : %s %s (was %s)", n, ok ? "aan" : "MISLUKT", known ? (before ? "1" : "0") : "?");
        }
        struct S32 { const char* m_Name; std::int32_t m_Value; };
        static const S32 ints[] = { { "MaxHartValue", 120 }, { "CurrentHart", 120 } };
        for (const auto& i : ints) {
            std::uintptr_t flag = 0;
            const int idx = FindSavedS32(Crc32(i.m_Name), flag);
            std::int32_t before = -1;
            ReadSavedS32(Crc32(i.m_Name), before);
            const bool ok = idx >= 0 && SetSavedS32Value(idx, flag, i.m_Value);
            Logging.Log("[botw-coop] startpakket : %s = %d %s (was %d)", i.m_Name, i.m_Value, ok ? "gezet" : "MISLUKT", before);
        }
        /* Stamina niet hier : SetPlayerVitals zet hem even later zoals een Godinnenbeeld. Stond de waarde al in de vlag (zo ging het
           tot 26-12-2026), dan zag het spel geen wijziging en bleef er in de save een wiel staan. */
        return true;
    }


}
