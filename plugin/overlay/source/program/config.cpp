#include "config.hpp"
#include "minigame_ramp.hpp"
#include "rupees.hpp"

#include "dynsym.hpp"

#include "lib.hpp"
#include <lib/log/logger_mgr.hpp>

#include <atomic>
#include <cstdio>
#include <cstring>

namespace coop::config {

    bool IsNicknameHex(const char* text) {
        const auto size = std::strlen(text);
        return size > 0 && size <= MaxNicknameHex && size % 2 == 0
            && std::strspn(text, "0123456789abcdefABCDEF") == size;
    }

    namespace {

        /* nn::fs::FileHandle : un pointeur opaque (en-tetes exlaunch, fs_types.hpp). */
        struct FileHandle {
            void* m_Handle;
        };

        /*
         * Fonctions du SDK resolues par nom. Les quatre fonctions de fichier sont
         * importees par le jeu lui-meme (noms releves dans la table d'import de main
         * 1.9.0). Le montage de la carte SD n'est pas importe par le jeu : on cherche
         * le symbole dans le SDK, et on s'en passe s'il est absent.
         */
        using OpenFn     = std::uint32_t (*)(FileHandle* out, const char* path, int mode);
        using GetSizeFn  = std::uint32_t (*)(long* size, FileHandle handle);
        using ReadFn     = std::uint32_t (*)(std::size_t* read, FileHandle handle, long offset, void* buffer, std::size_t size);
        using CloseFn    = void (*)(FileHandle handle);

        constexpr int OpenMode_Read = 1; /* nn::fs::OpenMode_Read */

        void ApplyLine(char* line) {
            unsigned a, b, c, d, port;
            if (std::sscanf(line, "relay=%u.%u.%u.%u:%u", &a, &b, &c, &d, &port) == 5
                && a < 256 && b < 256 && c < 256 && d < 256 && port > 0 && port < 65536) {
                g_HostIp[0] = static_cast<std::uint8_t>(a);
                g_HostIp[1] = static_cast<std::uint8_t>(b);
                g_HostIp[2] = static_cast<std::uint8_t>(c);
                g_HostIp[3] = static_cast<std::uint8_t>(d);
                g_HostPort = static_cast<std::uint16_t>(port);
            }
            if (std::strncmp(line, "password=", 9) == 0) {
                /* Mot de passe : jusqu'au premier espace, 63 caracteres au plus ; jamais journalise. */
                std::size_t n = 0;
                for (const char* p = line + 9; *p > ' ' && n < MaxPassword; p++)
                    g_Password[n++] = *p;
                g_Password[n] = '\0';
            }
            if (std::strncmp(line, "nickname_hex=", 13) == 0 && IsNicknameHex(line + 13))
                std::strcpy(g_NicknameHex, line + 13);
            unsigned flag = 0;
            /* Wat de spelers samen doen staat altijd aan (wens van de gebruiker, 22-12-2026) : regels als night_enemies=0 of raft=0 uit een
               oudere botw-coop.txt tellen niet meer. Elkaar raken blijft een keuze van de host (RULE FF). */
            if (std::sscanf(line, "enemy_anim=%u", &flag) == 1 && flag <= 2)
                g_EnemyAnim = flag;
            if (std::sscanf(line, "beast_eyes=%u", &flag) == 1 && flag <= 1)
                g_BeastEyes = flag != 0;
            if (std::sscanf(line, "beast_intercycle=%u", &flag) == 1 && flag <= 1)
                g_BeastIntercycle = flag != 0;
            if (std::sscanf(line, "dialogue=%u", &flag) == 1 && flag <= 2)
                g_Dialogue = flag;
            if (std::sscanf(line, "cutscene_range=%u", &flag) == 1 && flag <= 1000)
                g_CutsceneRangeM = static_cast<int>(flag);
            if (std::sscanf(line, "partner_range=%u", &flag) == 1 && flag >= 30 && flag <= 2000)
                g_PartnerRangeM = static_cast<int>(flag);
            if (std::sscanf(line, "other_pops=%u", &flag) == 1 && flag <= 2)
                g_OtherPops = static_cast<int>(flag);
            if (std::sscanf(line, "partner_hide=%u", &flag) == 1)
                g_PartnerHide = flag != 0;
            /* Niet meer "meal=" : een oudere botw-coop.txt zet daar nog 1. */
            if (std::sscanf(line, "meal_share=%u", &flag) == 1)
                g_Meal = flag != 0;
            if (std::sscanf(line, "extra_messages=%u", &flag) == 1)
                g_ExtraMessages = flag != 0;
            if (std::sscanf(line, "gestures=%u", &flag) == 1)
                g_Gestures = flag != 0;
            if (std::sscanf(line, "warp_look=%u", &flag) == 1)
                g_WarpLook = flag != 0;
            if (std::sscanf(line, "starter_kit=%u", &flag) == 1)
                g_StarterKit = flag != 0;
            if (std::sscanf(line, "minigames=%u", &flag) == 1)
                g_Minigames = flag != 0;
            if (std::sscanf(line, "minimap_edge=%u", &flag) == 1 && flag >= 40 && flag <= 1000)
                g_MinimapEdgeM = static_cast<int>(flag);
            /* pvp= uit een oudere launcher telt niet meer : de host kiest (RULE FF, pvp.hpp). */
            if (std::sscanf(line, "share_armor=%u", &flag) == 1)
                g_ShareArmor = flag != 0;
            if (std::sscanf(line, "tp_consent=%u", &flag) == 1)
                g_TpConsent = flag != 0;
            if (std::sscanf(line, "share_rupees=%u", &flag) == 1)
                coop::rupees::g_ShareRupees = flag != 0;
            if (std::sscanf(line, "partner_hud_ingame=%u", &flag) == 1)
                g_PartnerHudInGame.store(flag != 0, std::memory_order_relaxed);
            if (std::sscanf(line, "partner_icon=%u", &flag) == 1)
                g_PartnerIcon.store(flag != 0, std::memory_order_relaxed);
#ifdef COOP_REMOTE_PAD
            if (std::sscanf(line, "cutscene_again=%u", &flag) == 1)
                g_CutsceneAgain = flag != 0;
#endif
            if (std::sscanf(line, "partner_pins=%u", &flag) == 1)
                g_PartnerPins.store(flag != 0, std::memory_order_relaxed);
            if (std::strncmp(line, "role=guest", 10) == 0)
                g_RoleGuest = true;
            if (std::strncmp(line, "lang=", 5) == 0)
                g_English = (line[5] == 'e' || line[5] == 'E') && (line[6] == 'n' || line[6] == 'N');
            if (std::sscanf(line, "desktop_hud_port=%u", &flag) == 1 && flag <= 65535)
                g_DesktopHudPort.store(static_cast<std::uint16_t>(flag));
            if (std::sscanf(line, "mouse_port=%u", &flag) == 1 && flag <= 65535)
                g_MousePort.store(static_cast<std::uint16_t>(flag));
            if (std::sscanf(line, "icon_port=%u", &flag) == 1 && flag <= 65535)
                g_IconPort.store(static_cast<std::uint16_t>(flag));
#ifdef COOP_TEST_KIT
            if (std::sscanf(line, "socket_turns=%u", &flag) == 1)
                g_SocketTurns.store(flag != 0);
            if (std::sscanf(line, "socket_stress=%u", &flag) == 1)
                g_SocketStress.store(flag != 0);
#endif
            if (std::sscanf(line, "revive_delay=%u", &flag) == 1 && flag <= 3600)
                g_ReviveDelayS = static_cast<int>(flag);
            if (std::strncmp(line, "share_groups=", 13) == 0) {
                std::uint32_t groups = 0;
                for (const char* p = line + 13; *p != '\0'; p++)
                    if (*p >= '1' && *p <= '9')
                        groups |= 1u << (*p - '0');
                g_ShareGroups = groups & ~(1u << 4); /* kisten : ieder opent zijn eigen kist */
                if (groups & (1u << 2))
                    g_ShareGroups |= 1u << 10; /* kaartobjecten die vanzelf terugkomen horen bij groep 2 */
            }
        }

        /* Liste blanche : "CSF1", u32 n, n x u32 hachage trie, n x u8 groupe. */
        constexpr int MaxSyncFlags = 40000;
        std::uint32_t s_SyncHashes[MaxSyncFlags];
        std::uint8_t s_SyncGroups[MaxSyncFlags];

        std::uintptr_t s_Open = 0, s_Size = 0, s_Read = 0, s_Close = 0;

        void LoadSyncFlags() {
            FileHandle file {};
            std::uint32_t rc = reinterpret_cast<OpenFn>(s_Open)(&file, "content:/botw-coop/sync-flags.bin", OpenMode_Read);
            if (rc != 0) {
                Logging.Log("[botw-coop] config: geen witte lijst botw-coop/sync-flags.bin (0x%x) : GEEN vlag wordt gedeeld", rc);
                return;
            }
            long size = 0;
            std::uint8_t header[8] = {};
            std::size_t got = 0, gotHashes = 0, gotGroups = 0;
            std::uint32_t n = 0;
            rc = reinterpret_cast<GetSizeFn>(s_Size)(&size, file);
            if (rc == 0)
                rc = reinterpret_cast<ReadFn>(s_Read)(&got, file, 0, header, sizeof(header));
            std::memcpy(&n, header + 4, 4);
            const bool valid = rc == 0 && got == 8 && std::memcmp(header, "CSF1", 4) == 0 && n > 0 && n <= MaxSyncFlags
                && size == static_cast<long>(8 + 5ull * n);
            if (valid) {
                rc = reinterpret_cast<ReadFn>(s_Read)(&gotHashes, file, 8, s_SyncHashes, 4ull * n);
                if (rc == 0)
                    rc = reinterpret_cast<ReadFn>(s_Read)(&gotGroups, file, static_cast<long>(8 + 4ull * n), s_SyncGroups, n);
            }
            reinterpret_cast<CloseFn>(s_Close)(file);
            if (!valid || rc != 0 || gotHashes != 4ull * n || gotGroups != n) {
                Logging.Log("[botw-coop] config: witte lijst ongeldig (grootte %ld, %u items, code 0x%x) : GEEN vlag wordt gedeeld", size, n, rc);
                return;
            }
            for (std::uint32_t i = 1; i < n; i++)
                if (s_SyncHashes[i - 1] >= s_SyncHashes[i]) {
                    Logging.Log("[botw-coop] config: witte lijst niet gesorteerd (item %u) : GEEN vlag wordt gedeeld", i);
                    return;
                }
            int perGroup[11] = {};
            for (std::uint32_t i = 0; i < n; i++)
                perGroup[s_SyncGroups[i] < 11 ? s_SyncGroups[i] : 0]++;
            g_SyncFlagCount = static_cast<int>(n);
            Logging.Log("[botw-coop] config: witte lijst gelezen : %u vlaggen (voortgang %d, kaartobjecten %d, logische poorten %d, kisten %d, queststappen %d, Koroks %d, hartvaten %d, raadsels van de Goddelijke Beesten %d, unieke objecten %d, komt vanzelf terug %d), actieve groepen 0x%x",
                n, perGroup[1], perGroup[2], perGroup[3], perGroup[4], perGroup[5], perGroup[6], perGroup[7], perGroup[8], perGroup[9], perGroup[10], g_ShareGroups);
        }

        /* Pieces d'armure / armes : signature, u32 n, n x u32 CRC32 du nom de piece (tries), n x nom
           d'acteur sur NameLen octets (tools/build_puppet.py). */
        /* Armure : 413 pieces + 3 630 pieces teintes (« piece.kk ») avec la RomFS 1.9.0 (2026-11-15). */
        constexpr int MaxGear = 4500;
        constexpr int MaxWeapon = 600;
        constexpr int NameLen = 48;
        std::uint32_t s_GearHashBuf[MaxGear];
        char s_GearNameBuf[MaxGear][NameLen];
        std::uint32_t s_WeaponHashBuf[MaxWeapon];
        char s_WeaponNameBuf[MaxWeapon][NameLen];
        /* Noms en clair : 992 avec la RomFS 1.9.0, textes EUfr (2026-11-15). */
        constexpr int MaxItemNames = 1500;
        std::uint32_t s_ItemHashBuf[MaxItemNames];
        char s_ItemNameBuf[MaxItemNames][NameLen];
        struct ModelMap {
            const char*   m_Path;
            const char*   m_Magic;
            const char*   m_What;
            std::uint32_t* m_Hashes;
            char          (*m_Names)[NameLen];
            int           m_Max;
            std::atomic<int>* m_Count;
            const char*   m_FollowMagic = nullptr;   /* tweede soort van hetzelfde bestand : g_GearFollows */
        };
        ModelMap s_GearMap { "content:/botw-coop/gear-map.bin", "CGM1", "pieces d'armure", s_GearHashBuf, s_GearNameBuf, MaxGear, &g_GearCount, "CGM2" };
        ModelMap s_WeaponMap { "content:/botw-coop/weapon-map.bin", "CWM1", "armes", s_WeaponHashBuf, s_WeaponNameBuf, MaxWeapon, &g_WeaponCount };
        ModelMap s_ItemNameMap { "content:/botw-coop/item-names.bin", "CIN1", "noms d'objets", s_ItemHashBuf, s_ItemNameBuf, MaxItemNames, &g_ItemNameCount };

        void LoadModelMap(ModelMap& map) {
            auto* s_GearHashes = map.m_Hashes;
            auto* s_GearNames = map.m_Names;
            constexpr int GearNameLen = NameLen;
            const std::uint32_t cap = static_cast<std::uint32_t>(map.m_Max);
            FileHandle file {};
            std::uint32_t rc = reinterpret_cast<OpenFn>(s_Open)(&file, map.m_Path, OpenMode_Read);
            if (rc != 0) {
                Logging.Log("[botw-coop] config: geen %s (0x%x) : %s van de partner niet getoond", map.m_Path, rc, map.m_What);
                return;
            }
            long size = 0;
            std::uint8_t header[8] = {};
            std::size_t got = 0, gotHashes = 0, gotNames = 0;
            std::uint32_t n = 0;
            rc = reinterpret_cast<GetSizeFn>(s_Size)(&size, file);
            if (rc == 0)
                rc = reinterpret_cast<ReadFn>(s_Read)(&got, file, 0, header, sizeof(header));
            std::memcpy(&n, header + 4, 4);
            const bool follows = map.m_FollowMagic != nullptr && std::memcmp(header, map.m_FollowMagic, 4) == 0;
            const bool valid = rc == 0 && got == 8 && (follows || std::memcmp(header, map.m_Magic, 4) == 0) && n > 0 && n <= cap
                && size == static_cast<long>(8 + (4ull + GearNameLen) * n);
            if (valid) {
                rc = reinterpret_cast<ReadFn>(s_Read)(&gotHashes, file, 8, s_GearHashes, 4ull * n);
                if (rc == 0)
                    rc = reinterpret_cast<ReadFn>(s_Read)(&gotNames, file, static_cast<long>(8 + 4ull * n), s_GearNames, 1ull * GearNameLen * n);
            }
            reinterpret_cast<CloseFn>(s_Close)(file);
            if (!valid || rc != 0 || gotHashes != 4ull * n || gotNames != 1ull * GearNameLen * n) {
                Logging.Log("[botw-coop] config: %s ongeldig (grootte %ld, %u items, code 0x%x)", map.m_Path, size, n, rc);
                return;
            }
            for (std::uint32_t i = 0; i < n; i++) {
                s_GearNames[i][GearNameLen - 1] = '\0';
                if (i > 0 && s_GearHashes[i - 1] >= s_GearHashes[i]) {
                    Logging.Log("[botw-coop] config: %s niet gesorteerd (item %u)", map.m_Path, i);
                    return;
                }
            }
            if (map.m_FollowMagic != nullptr) {
                g_GearFollows.store(follows);
                Logging.Log("[botw-coop] config: kleding van de partner %s", follows ? "volgt de botten van het lijf (geen eigen reeksen)" : "speelt eigen reeksen");
            }
            map.m_Count->store(static_cast<int>(n), std::memory_order_release);
            Logging.Log("[botw-coop] config: %u %s te tonen bij de partner", n, map.m_What);
        }

        void LoadGearMap() {
            LoadModelMap(s_GearMap);
            LoadModelMap(s_WeaponMap);
            /* lang=en : Engelse namen (item-names-en.bin) ; ontbreekt dat bestand, dan de Nederlandse. */
            if (g_English) {
                ModelMap english = s_ItemNameMap;
                english.m_Path = "content:/botw-coop/item-names-en.bin";
                LoadModelMap(english);
                if (g_ItemNameCount.load(std::memory_order_acquire) > 0)
                    return;
            }
            LoadModelMap(s_ItemNameMap);
        }

        /* Points de voyage (tools/build_travel_points.py) : texte, une ligne « X Y Z carte point ». */
        TravelPoint s_Travel[MaxTravelPoints];
        char s_TravelText[16384];

        void LoadTravelPoints() {
            FileHandle file {};
            std::uint32_t rc = reinterpret_cast<OpenFn>(s_Open)(&file, "content:/botw-coop/travel-points.txt", OpenMode_Read);
            if (rc != 0) {
                Logging.Log("[botw-coop] config: geen botw-coop/travel-points.txt (0x%x) : geen reis naar een verre partner", rc);
                return;
            }
            long size = 0;
            std::size_t got = 0;
            rc = reinterpret_cast<GetSizeFn>(s_Size)(&size, file);
            const bool fits = rc == 0 && size > 0 && size < static_cast<long>(sizeof(s_TravelText));
            if (fits)
                rc = reinterpret_cast<ReadFn>(s_Read)(&got, file, 0, s_TravelText, static_cast<std::size_t>(size));
            reinterpret_cast<CloseFn>(s_Close)(file);
            if (!fits || rc != 0 || got != static_cast<std::size_t>(size)) {
                Logging.Log("[botw-coop] config: travel-points.txt onleesbaar (grootte %ld, code 0x%x)", size, rc);
                return;
            }
            s_TravelText[got] = '\0';
            int n = 0;
            for (char* line = s_TravelText; line != nullptr && *line != '\0' && n < MaxTravelPoints;) {
                char* next = std::strchr(line, '\n');
                if (next != nullptr)
                    *next++ = '\0';
                TravelPoint& t = s_Travel[n];
                if (std::sscanf(line, "%f %f %f %23s %31s", &t.m_Pos[0], &t.m_Pos[1], &t.m_Pos[2], t.m_Map, t.m_StartPos) == 5
                    && std::strncmp(t.m_Map, "MainField/", 10) == 0)
                    n++;
                line = next;
            }
            g_TravelPointCount.store(n, std::memory_order_release);
            Logging.Log("[botw-coop] config: %d reispunten (heiligdommen, torens)", n);
        }

        /* Cinematiques partageables (tools/build_cutscenes.py) : un nom d'evenement par ligne. */
        constexpr int MaxCutscenes = 256;
        char s_Cutscenes[MaxCutscenes][16];
        std::atomic<int> s_CutsceneCount { 0 };
        char s_CutsceneText[8192];

        void LoadCutscenes() {
            FileHandle file {};
            std::uint32_t rc = reinterpret_cast<OpenFn>(s_Open)(&file, "content:/botw-coop/cutscenes.txt", OpenMode_Read);
            if (rc != 0) {
                Logging.Log("[botw-coop] config: geen botw-coop/cutscenes.txt (0x%x) : geen cutscene gedeeld", rc);
                return;
            }
            long size = 0;
            std::size_t got = 0;
            rc = reinterpret_cast<GetSizeFn>(s_Size)(&size, file);
            const bool fits = rc == 0 && size > 0 && size < static_cast<long>(sizeof(s_CutsceneText));
            if (fits)
                rc = reinterpret_cast<ReadFn>(s_Read)(&got, file, 0, s_CutsceneText, static_cast<std::size_t>(size));
            reinterpret_cast<CloseFn>(s_Close)(file);
            if (!fits || rc != 0 || got != static_cast<std::size_t>(size)) {
                Logging.Log("[botw-coop] config: cutscenes.txt onleesbaar (grootte %ld, code 0x%x)", size, rc);
                return;
            }
            s_CutsceneText[got] = '\0';
            int n = 0;
            for (char* line = s_CutsceneText; line != nullptr && *line != '\0' && n < MaxCutscenes;) {
                char* next = std::strchr(line, '\n');
                if (next != nullptr)
                    *next++ = '\0';
                if (std::sscanf(line, "%15s", s_Cutscenes[n]) == 1 && std::strncmp(s_Cutscenes[n], "Demo", 4) == 0)
                    n++;
                line = next;
            }
            s_CutsceneCount.store(n, std::memory_order_release);
            Logging.Log("[botw-coop] config: %d deelbare cutscenes", n);
        }

        /* Waarden voor elkaar raken (tools/build_combat_stats.py) : "W naam kracht soort" en "A naam verdediging basis". */
        constexpr int MaxCombatStats = 1024;
        struct CombatStat {
            std::uint32_t m_Hash;
            std::uint32_t m_Base;   /* kleding : basisversie ; wapen : 0 */
            std::int16_t  m_Value;
            char          m_Kind;   /* 's' 'l' 'p' 'b' wapen, 'A' kleding */
        };
        CombatStat s_Combat[MaxCombatStats];
        std::atomic<int> s_CombatCount { 0 };
        char s_CombatText[40000];

        std::uint32_t NameCrc(const char* s) {
            std::uint32_t crc = 0xffffffffu;
            for (; *s; ++s) {
                crc ^= static_cast<std::uint8_t>(*s);
                for (int k = 0; k < 8; k++)
                    crc = (crc >> 1) ^ (0xedb88320u & (0u - (crc & 1u)));
            }
            return ~crc;
        }

        void LoadCombatStats() {
            FileHandle file {};
            std::uint32_t rc = reinterpret_cast<OpenFn>(s_Open)(&file, "content:/botw-coop/combat-stats.txt", OpenMode_Read);
            if (rc != 0) {
                Logging.Log("[botw-coop] config: geen botw-coop/combat-stats.txt (0x%x) : klappen tussen spelers zonder spelwaarden", rc);
                return;
            }
            long size = 0;
            std::size_t got = 0;
            rc = reinterpret_cast<GetSizeFn>(s_Size)(&size, file);
            const bool fits = rc == 0 && size > 0 && size < static_cast<long>(sizeof(s_CombatText));
            if (fits)
                rc = reinterpret_cast<ReadFn>(s_Read)(&got, file, 0, s_CombatText, static_cast<std::size_t>(size));
            reinterpret_cast<CloseFn>(s_Close)(file);
            if (!fits || rc != 0 || got != static_cast<std::size_t>(size)) {
                Logging.Log("[botw-coop] config: combat-stats.txt onleesbaar (grootte %ld, code 0x%x)", size, rc);
                return;
            }
            s_CombatText[got] = '\0';
            int n = 0, weapons = 0;
            for (char* line = s_CombatText; line != nullptr && *line != '\0' && n < MaxCombatStats;) {
                char* next = std::strchr(line, '\n');
                if (next != nullptr)
                    *next++ = '\0';
                char type = 0, kind = 0;
                char name[48] = {}, base[48] = {};
                int value = 0;
                if (std::sscanf(line, "%c %47s %d %47s", &type, name, &value, base) == 4 && value >= 0 && value < 10000) {
                    CombatStat c {};
                    c.m_Hash = NameCrc(name);
                    c.m_Value = static_cast<std::int16_t>(value);
                    if (type == 'W' && base[1] == '\0' && std::strchr("slpb", base[0]) != nullptr) {
                        kind = base[0];
                        c.m_Kind = kind;
                        s_Combat[n++] = c;
                        weapons++;
                    } else if (type == 'A') {
                        c.m_Kind = 'A';
                        c.m_Base = NameCrc(base);
                        s_Combat[n++] = c;
                    }
                }
                line = next;
            }
            /* Tri op hachage voor binair zoeken (insertion : ~600 regels, eenmalig). */
            for (int i = 1; i < n; i++) {
                const CombatStat v = s_Combat[i];
                int j = i - 1;
                while (j >= 0 && s_Combat[j].m_Hash > v.m_Hash) {
                    s_Combat[j + 1] = s_Combat[j];
                    j--;
                }
                s_Combat[j + 1] = v;
            }
            s_CombatCount.store(n, std::memory_order_release);
            Logging.Log("[botw-coop] config: gevechtswaarden : %d wapens, %d stukken harnas", weapons, n - weapons);
        }

        /* Eigen banen voor de minigames (tools/build_tracks.py). Zonder dit bestand zijn er geen, en zegt minigame_ramp dat zelf. */
        void LoadTracks() {
            static std::uint8_t s_Data[24576];
            FileHandle file {};
            long size = 0;
            std::size_t got = 0;
            if (reinterpret_cast<OpenFn>(s_Open)(&file, "content:/botw-coop/tracks.bin", OpenMode_Read) == 0) {
                const bool fits = reinterpret_cast<GetSizeFn>(s_Size)(&size, file) == 0 && size > 0 && size <= static_cast<long>(sizeof(s_Data));
                if (!fits || reinterpret_cast<ReadFn>(s_Read)(&got, file, 0, s_Data, static_cast<std::size_t>(size)) != 0)
                    got = 0;
                reinterpret_cast<CloseFn>(s_Close)(file);
            }
            coop::minigame_ramp::Take(s_Data, static_cast<long>(got));
        }

        const CombatStat* FindCombat(std::uint32_t hash) {
            int lo = 0, hi = s_CombatCount.load(std::memory_order_acquire) - 1;
            while (lo <= hi) {
                const int mid = (lo + hi) / 2;
                if (s_Combat[mid].m_Hash == hash)
                    return &s_Combat[mid];
                if (s_Combat[mid].m_Hash < hash)
                    lo = mid + 1;
                else
                    hi = mid - 1;
            }
            return nullptr;
        }

        /* Le Link du partenaire est-il installe (RomFS du mod, tools/build_puppet.py) ? */
        void CheckPuppet() {
            FileHandle file {};
            const std::uint32_t rc = reinterpret_cast<OpenFn>(s_Open)(&file, "content:/Actor/Pack/CoopPlayer.sbactorpack", OpenMode_Read);
            if (rc == 0)
                reinterpret_cast<CloseFn>(s_Close)(file);
            g_PuppetInstalled.store(rc == 0 ? 1 : 0, std::memory_order_release);
            Logging.Log("[botw-coop] config: Link van de partner (CoopPlayer) %s (0x%x)", rc == 0 ? "geplaatst" : "afwezig, NPC in de plaats", rc);
        }

        const char* Lookup(const ModelMap& map, std::uint32_t pieceHash) {
            int lo = 0, hi = map.m_Count->load(std::memory_order_acquire) - 1;
            while (lo <= hi) {
                const int mid = (lo + hi) / 2;
                if (map.m_Hashes[mid] == pieceHash)
                    return map.m_Names[mid];
                if (map.m_Hashes[mid] < pieceHash)
                    lo = mid + 1;
                else
                    hi = mid - 1;
            }
            return nullptr;
        }

    }

    bool IsSharedCutscene(const char* event) {
        const int n = s_CutsceneCount.load(std::memory_order_acquire);
        for (int i = 0; i < n; i++)
            if (std::strcmp(s_Cutscenes[i], event) == 0)
                return true;
        return false;
    }

    const TravelPoint* GetTravelPoint(int index) {
        return index >= 0 && index < g_TravelPointCount.load(std::memory_order_acquire) ? &s_Travel[index] : nullptr;
    }

    const char* GearActorFor(std::uint32_t pieceHash) { return Lookup(s_GearMap, pieceHash); }
    const char* WeaponActorFor(std::uint32_t weaponHash) { return Lookup(s_WeaponMap, weaponHash); }
    const char* ItemNameFor(std::uint32_t actorHash) { return Lookup(s_ItemNameMap, actorHash); }

    int WeaponPower(std::uint32_t nameHash, char& kind) {
        const CombatStat* c = FindCombat(nameHash);
        if (c == nullptr || c->m_Kind == 'A')
            return 0;
        kind = c->m_Kind;
        return c->m_Value;
    }

    int ArmorDefence(std::uint32_t nameHash, std::uint32_t& baseHash) {
        const CombatStat* c = FindCombat(nameHash);
        if (c == nullptr || c->m_Kind != 'A')
            return -1;
        baseHash = c->m_Base;
        return c->m_Value;
    }

    int CombatStatCount() { return s_CombatCount.load(std::memory_order_acquire); }

    int SyncFlagGroup(std::uint32_t hash) {
        int lo = 0, hi = g_SyncFlagCount - 1;
        while (lo <= hi) {
            const int mid = (lo + hi) / 2;
            if (s_SyncHashes[mid] == hash)
                return s_SyncGroups[mid];
            if (s_SyncHashes[mid] < hash)
                lo = mid + 1;
            else
                hi = mid - 1;
        }
        return 0;
    }

    int SyncFlagsOfGroup(int group, std::uint32_t* out, int max) {
        int n = 0;
        for (int i = 0; i < g_SyncFlagCount; i++)
            if (s_SyncGroups[i] == group && n++ < max)
                out[n - 1] = s_SyncHashes[i];
        return n;
    }

    void Load() {
        const auto openAddr  = coop::dynsym::Find("_ZN2nn2fs8OpenFileEPNS0_10FileHandleEPKci");
        const auto sizeAddr  = coop::dynsym::Find("_ZN2nn2fs11GetFileSizeEPlNS0_10FileHandleE");
        const auto readAddr  = coop::dynsym::Find("_ZN2nn2fs8ReadFileEPmNS0_10FileHandleElPvm");
        const auto closeAddr = coop::dynsym::Find("_ZN2nn2fs9CloseFileENS0_10FileHandleE");

        if (openAddr == 0 || sizeAddr == 0 || readAddr == 0 || closeAddr == 0) {
            Logging.Log("[botw-coop] config: bestandsfuncties niet gevonden (openen=%d grootte=%d lezen=%d sluiten=%d), standaardinstellingen",
                openAddr != 0, sizeAddr != 0, readAddr != 0, closeAddr != 0);
            return;
        }
        s_Open = openAddr;
        s_Size = sizeAddr;
        s_Read = readAddr;
        s_Close = closeAddr;
        struct AfterConfig {
            ~AfterConfig() { LoadSyncFlags(); LoadGearMap(); CheckPuppet(); LoadTravelPoints(); LoadCutscenes(); LoadCombatStats(); LoadTracks(); } /* apres la lecture des reglages (share_groups) */
        } afterConfig;

        /*
         * "content:" est le point de montage des donnees du jeu (RomFS), monte par le
         * jeu lui-meme (chaine "content://" dans main). Le fichier y est ajoute par le
         * dossier romfs du mod. La carte SD n'est pas utilisable : MountSdCardForDebug
         * renvoie 0x320002 sous Ryujinx (essai cfg1 du 2026-11-11).
         */
        FileHandle file {};
        const std::uint32_t openRc = reinterpret_cast<OpenFn>(openAddr)(&file, "content:/botw-coop.txt", OpenMode_Read);
        if (openRc != 0) {
            Logging.Log("[botw-coop] config: geen bestand romfs/botw-coop.txt (0x%x), standaardrelay %u.%u.%u.%u:%u",
                openRc, g_HostIp[0], g_HostIp[1], g_HostIp[2], g_HostIp[3], g_HostPort);
            return;
        }
        static char text[2048];
        long size = 0;
        std::size_t got = 0;
        std::uint32_t rc = reinterpret_cast<GetSizeFn>(sizeAddr)(&size, file);
        if (rc == 0 && size > 0) {
            const std::size_t want = static_cast<std::size_t>(size) < sizeof(text) - 1 ? static_cast<std::size_t>(size) : sizeof(text) - 1;
            rc = reinterpret_cast<ReadFn>(readAddr)(&got, file, 0, text, want);
        }
        reinterpret_cast<CloseFn>(closeAddr)(file);
        if (rc != 0) {
            Logging.Log("[botw-coop] config: lezen onmogelijk (0x%x), standaardinstellingen", rc);
            return;
        }
        text[got < sizeof(text) ? got : sizeof(text) - 1] = '\0';

        for (char* line = text; line != nullptr && *line != '\0';) {
            char* end = std::strpbrk(line, "\r\n");
            if (end != nullptr)
                *end++ = '\0';
            ApplyLine(line);
            line = end;
        }

        Logging.Log("[botw-coop] config: spelden van de partner : %s, zijn icoon op de kaart : %s", g_PartnerPins.load(std::memory_order_relaxed) ? "tonen" : "niet tonen",
            g_PartnerIcon.load(std::memory_order_relaxed) ? "tonen" : "niet tonen");
        Logging.Log("[botw-coop] config: bestand gelezen (%lu bytes), relay = %u.%u.%u.%u:%u, sessiewachtwoord : %s",
            got, g_HostIp[0], g_HostIp[1], g_HostIp[2], g_HostIp[3], g_HostPort, g_Password[0] != '\0' ? "ja" : "nee");
    }

}
