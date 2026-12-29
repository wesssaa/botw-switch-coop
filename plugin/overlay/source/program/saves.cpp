#include "saves.hpp"

#include "clock.hpp"
#include "dynsym.hpp"
#include "minigame_save_rules.hpp"
#include "sha256.hpp"

#include "lib.hpp"
#include <lib/log/logger_mgr.hpp>

#include <atomic>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>

namespace coop::saves {

    namespace {

        struct FileHandle { void* m_Handle; };
        struct DirectoryHandle { void* m_Handle; };
        struct WriteOption { int m_Flags; };

        /* nn::fs::DirectoryEntry : nom (0x301 octets), type a +0x304 (0 dossier, 1 fichier), taille a
           +0x308 ; 0x310 octets (en-tetes exlaunch nn/fs/fs_types.hpp ; type a +0x304 d'apres botw-coop). */
        struct DirectoryEntry {
            char m_Name[0x301];
            char m_Pad[3];
            std::int8_t m_Type;
            char m_Pad2[3];
            std::int64_t m_Size;
        };
        static_assert(sizeof(DirectoryEntry) == 0x310);

        constexpr int OpenMode_Read = 1, OpenMode_Write = 2, OpenMode_Append = 4;
        constexpr int OpenDirMode_All = 3;
        constexpr Result PathNotFound = MAKERESULT(2, 1);
        constexpr Result SaveUnavailable = MAKERESULT(2, 6400);

        /* Fonctions annexes (non accrochees), resolues par nom. */
        using ReadDirFn   = std::uint32_t (*)(std::int64_t*, DirectoryEntry*, DirectoryHandle, std::int64_t);
        using CloseDirFn  = void (*)(DirectoryHandle);
        using ReadFn      = std::uint32_t (*)(std::size_t*, FileHandle, std::int64_t, void*, std::size_t);
        using WriteFn     = std::uint32_t (*)(FileHandle, std::int64_t, const void*, std::size_t, const WriteOption&);
        using FlushFn     = std::uint32_t (*)(FileHandle);
        using CloseFn     = void (*)(FileHandle);
        using CommitFn    = std::uint32_t (*)(const char*);
        ReadDirFn s_ReadDir = nullptr;
        CloseDirFn s_CloseDir = nullptr;
        ReadFn s_Read = nullptr;
        WriteFn s_Write = nullptr;
        FlushFn s_Flush = nullptr;
        CloseFn s_Close = nullptr;
        CommitFn s_Commit = nullptr;

        std::atomic<int> s_State { 0 };  /* 0 : copie à préparer, 1 : prête, -1 : inaccessible */
        std::atomic_flag s_SeedLock = ATOMIC_FLAG_INIT;
        std::atomic<std::uint32_t> s_Logged { 0 };

        bool IsSavePath(const char* p) {
            return p != nullptr && std::strncmp(p, "save:", 5) == 0;
        }

        bool Seed();

        /* Tijdens een minigame : save:/coop alleen lezen, schrijven gaat naar save:/coop-mini (minigame_save_rules.hpp). */
        std::atomic<bool> s_ReadOnly { false };
        void MakeMiniFolders(const char* path);

        /* nullptr bloque l'opération quand le chemin coop ne peut pas être utilisé. write : een schrijfactie. mini : of die naar
           save:/coop-mini gaat ; dan mag er niets mislukken, want op een fout bij het opslaan kan het spel stoppen. */
        const char* Map(const char* path, char* buf, std::size_t cap, bool write = false, bool* mini = nullptr) {
            if (!IsSavePath(path))
                return path;
            const char* rest = path + 5;
            while (*rest == '/')
                rest++;
            for (const char* segment = rest; *segment != '\0';) {
                const auto length = std::strcspn(segment, "/\\");
                if (length == 2 && segment[0] == '.' && segment[1] == '.')
                    return nullptr;
                segment += length;
                if (*segment != '\0')
                    segment++;
            }
            if (s_State.load(std::memory_order_acquire) == 0) {
                while (s_SeedLock.test_and_set(std::memory_order_acquire)) { }
                if (s_State.load(std::memory_order_acquire) == 0) {
                    const bool seeded = Seed();
                    s_State.store(seeded ? 1 : -1, std::memory_order_release);
                    if (!seeded)
                        Logging.Log("[botw-coop] savegames : coop-kopie ontoegankelijk, toegang tot save: geweigerd");
                }
                s_SeedLock.clear(std::memory_order_release);
            }
            if (s_State.load(std::memory_order_acquire) != 1)
                return nullptr;
            if (write && s_ReadOnly.load(std::memory_order_acquire)) {
                if (!minigame_save::MiniPath(rest, buf, cap))
                    return nullptr;
                static std::atomic<int> s_Logs { 0 };
                if (s_Logs.fetch_add(1, std::memory_order_relaxed) < 20)
                    Logging.Log("[botw-coop] minigame : schrijven naar %s gaat naar %s", path, buf);
                MakeMiniFolders(buf);
                *mini = true;
                return buf;
            }
            if (std::strncmp(rest, "coop", 4) == 0 && (rest[4] == '/' || rest[4] == '\0'))
                return path;
            const int n = std::snprintf(buf, cap, "save:/coop/%s", rest);
            if (n <= 0 || static_cast<std::size_t>(n) >= cap)
                return nullptr;
            if (s_Logged.fetch_add(1, std::memory_order_relaxed) < 30)
                Logging.Log("[botw-coop] savegames : %s -> %s", path, buf);
            return buf;
        }

        /* ---- Evenements de sauvegarde (saves.hpp, SaveEvents) ----
           Le fil SaveMgrThread du jeu ouvre, ecrit, ferme puis engage le point. Un seul point est suivi a la fois. */
        std::atomic<void*> s_SaveHandle { nullptr };
        std::atomic<int> s_SaveSlot { -1 };
        std::atomic<std::int64_t> s_SaveBytes { 0 };
        std::atomic<bool> s_SaveFailed { false };
        std::atomic<int> s_ClosedSlot { -1 };      /* point ecrit et ferme, en attente du commit */
        std::atomic<std::uint32_t> s_Committed { 0 };
        std::atomic<int> s_CommittedSlot { -1 };
        std::atomic<std::uint32_t> s_Loaded { 0 };
        std::atomic<int> s_LoadedSlot { -1 };

        /* ---- Annexe de transfert : save:/coop/<N>/coop_tx.txt, ecrite a la fermeture de game_data.sav, avant le
           commit natif qui engage les deux (docs/TRANSACTIONS_OBJETS.md). Contenu : « COOPTX 1 », profil, revision,
           puis une ligne « D|C <transfert> » par marqueur. Limite connue : le jeu fige ses donnees a la demande de
           sauvegarde (main+0x1152054), plus tot ; un marqueur ajoute entre les deux serait dans l'annexe sans que
           l'inventaire du point en tienne compte. A lever avant de raccorder un objet (crochet sur la demande). */
        constexpr int MaxMarkers = 512;  /* jamais d'eviction : un marqueur retire ferait croire a un credit perdu */
        static_assert(MaxMarkers == sizeof(LoadReport::m_Markers) / sizeof(Marker));
        Marker s_Markers[MaxMarkers];
        int s_MarkerCount = 0;
        std::atomic_flag s_MarkerLock = ATOMIC_FLAG_INIT;
        std::uint64_t s_RevisionMax = 0;            /* plus grande revision attribuee (save:/coop/revision.max) */
        std::uint64_t s_PendingRevision = 0;        /* revision ecrite dans l'annexe du point en attente du commit */
        LoadReport s_Report {};                     /* dernier point charge ou engage, a envoyer au relais */
        char s_Party[9] = {};                       /* partie coop du relais connecte (saves::SetParty) */
        Marker s_Settle[MaxMarkers];                /* dernier ensemble de candidats au solde (TXS) */
        char s_SettleParty[sizeof(s_Party)] = {};
        int s_SettleCount = 0;
        int s_NextSettle = 0;
        void FindUniversalMarkers();
        std::atomic<bool> s_ReportDirty { false };

        /* Marqueurs figes a la demande de sauvegarde : ce sont eux que l'annexe porte, pas ceux ajoutes ensuite. */
        Marker s_SnapMarkers[MaxMarkers];
        int s_SnapCount = 0;
        std::atomic<bool> s_SnapValid { false };
        /* Kenmerk van de teruggezette Koroks en van de oude resten (saves.hpp, KorokMark), onder hetzelfde slot. */
        constexpr const char* MarkNames[] = { " korok ", " resten " };
        std::uint32_t s_KorokMark[2] = {}, s_SnapKorokMark[2] = {}, s_KorokLoad = 0;
        /* Kenmerk van de co-op-wereld (saves.hpp, WorldMark). */
        struct World {
            std::uint64_t m_Id = 0;
            world_rules::Progress m_Progress;
        };
        World s_World, s_SnapWorld;
        Money s_Money, s_SnapMoney, s_LoadedMoney;
        std::uint32_t s_WorldLoad = 0;
        std::uint64_t s_Owed[MaxOwed] = {}, s_SnapOwed[MaxOwed] = {};   /* 0 : leeg */
        std::atomic<std::uint64_t> s_BusySinceUs { 0 };  /* 0 : aucune sauvegarde en cours */

        void WriteAnnex(int slot);   /* definies apres les crochets dont elles appellent les fonctions d'origine */
        void ReadAnnex(int slot);

        struct MarkerLock {
            MarkerLock() { while (s_MarkerLock.test_and_set(std::memory_order_acquire)) { } }
            ~MarkerLock() { s_MarkerLock.clear(std::memory_order_release); }
        };

        void PublishReport(bool known, std::uint64_t revision, const char* why) {
            {
                MarkerLock lock;
                s_Report.m_Known = known;
                s_Report.m_Revision = revision;
                s_Report.m_Count = known ? s_MarkerCount : 0;
                for (int i = 0; i < s_Report.m_Count; i++)
                    s_Report.m_Markers[i] = s_Markers[i];
            }
            s_ReportDirty.store(true, std::memory_order_release);
            if (known)
                FindUniversalMarkers();
            Logging.Log("[botw-coop] transfers : %s, revisie %lu, %d markering(en)%s", why, static_cast<unsigned long>(revision),
                        known ? s_Report.m_Count : 0, known ? "" : " (herkomst onbekend)");
        }

        /* SaveMgr, demandes de sauvegarde 1.9.0 (main+0x1152054 et +0x11520d4, desassemblees) :
           bool f(SaveMgr* this, int dossier) ; 0 si le gestionnaire est occupe (+0x38 non nul), sinon +0x38 = 2,
           dossier en +0x148 et commande 2 au fil SaveMgrThread. */
        constexpr std::uintptr_t SaveRequestA = 0x1152054, SaveRequestB = 0x11520d4, SaveBlocked = 0xd4d09c;

        void BeginSave() {
            if (s_ReadOnly.load(std::memory_order_acquire))
                return; /* gaat naar save:/coop-mini : er wordt geen punt vastgelegd */
            {
                MarkerLock lock;
                s_SnapCount = s_MarkerCount;
                for (int i = 0; i < s_MarkerCount; i++)
                    s_SnapMarkers[i] = s_Markers[i];
                std::memcpy(s_SnapKorokMark, s_KorokMark, sizeof(s_KorokMark));
                std::memcpy(s_SnapOwed, s_Owed, sizeof(s_Owed));
                s_SnapWorld = s_World;
                s_SnapMoney = s_Money;
            }
            s_SnapValid.store(true, std::memory_order_release);
            s_BusySinceUs.store(coop::clock::NowUs() | 1, std::memory_order_release);
        }

        void EndSave() {
            s_SnapValid.store(false, std::memory_order_release);
            s_BusySinceUs.store(0, std::memory_order_release);
        }

        /* Fige avant l'envoi de la commande : le fil du jeu peut serialiser aussitot. */
        bool BeforeRequest() {
            const bool wasBusy = s_BusySinceUs.load(std::memory_order_acquire) != 0;
            if (!wasBusy)
                BeginSave();
            return wasBusy;
        }

        bool AfterRequest(bool accepted, bool wasBusy, int slot) {
            if (!accepted && !wasBusy)
                EndSave();
            else if (accepted)
                Logging.Log("[botw-coop] savegames : opslagverzoek (map %d), %d markering(en) vastgezet", slot, s_SnapCount);
            return accepted;
        }

        HOOK_DEFINE_TRAMPOLINE(SaveRequestHookA) {
            static bool Callback(void* mgr, int slot) {
                const bool wasBusy = BeforeRequest();
                return AfterRequest(Orig(mgr, slot), wasBusy, slot);
            }
        };
        HOOK_DEFINE_TRAMPOLINE(SaveRequestHookB) {
            static bool Callback(void* mgr, int slot) {
                const bool wasBusy = BeforeRequest();
                return AfterRequest(Orig(mgr, slot), wasBusy, slot);
            }
        };

        /* « save:/coop/<N>/game_data.sav » -> N, sinon -1. */
        int GameDataSlot(const char* path) {
            constexpr char prefix[] = "save:/coop/";
            if (path == nullptr || std::strncmp(path, prefix, sizeof(prefix) - 1) != 0)
                return -1;
            const char* p = path + sizeof(prefix) - 1;
            int slot = 0, digits = 0;
            for (; *p >= '0' && *p <= '9' && digits < 3; ++p, ++digits)
                slot = slot * 10 + (*p - '0');
            return digits > 0 && std::strcmp(p, "/game_data.sav") == 0 ? slot : -1;
        }

        void PrepareMiniFile(const char* path);

        HOOK_DEFINE_TRAMPOLINE(OpenFileHook) {
            static std::uint32_t Callback(FileHandle* out, const char* path, int mode) {
                char buf[0x320];
                bool mini = false;
                const char* mapped = Map(path, buf, sizeof(buf), (mode & (OpenMode_Write | OpenMode_Append)) != 0, &mini);
                if (!mapped)
                    return SaveUnavailable;
                if (mini) {
                    PrepareMiniFile(mapped);
                    mode |= OpenMode_Append;    /* hij begint leeg */
                }
                const auto result = Orig(out, mapped, mode);
                const int slot = result == 0 ? GameDataSlot(mapped) : -1;
                if (slot >= 0 && (mode & OpenMode_Write)) {
                    s_SaveHandle.store(out->m_Handle);
                    s_SaveSlot.store(slot);
                    s_SaveBytes.store(0);
                    s_SaveFailed.store(false);
                    s_ClosedSlot.store(-1);
                } else if (slot >= 0) {
                    s_LoadedSlot.store(slot);
                    const auto n = s_Loaded.fetch_add(1) + 1;
                    Logging.Log("[botw-coop] savegames : lezen van punt %d (lezing nr.%u)", slot, n);
                    ReadAnnex(slot);
                }
                return result;
            }
        };
        HOOK_DEFINE_TRAMPOLINE(WriteFileHook) {
            static std::uint32_t Callback(FileHandle file, std::int64_t offset, const void* data, std::size_t size, const WriteOption& option) {
                const auto result = Orig(file, offset, data, size, option);
                if (file.m_Handle != nullptr && file.m_Handle == s_SaveHandle.load()) {
                    if (result != 0)
                        s_SaveFailed.store(true);
                    else
                        s_SaveBytes.fetch_add(static_cast<std::int64_t>(size));
                }
                return result;
            }
        };
        HOOK_DEFINE_TRAMPOLINE(CloseFileHook) {
            static void Callback(FileHandle file) {
                void* expected = file.m_Handle;
                const bool tracked = expected != nullptr && s_SaveHandle.compare_exchange_strong(expected, nullptr);
                Orig(file);
                if (tracked && !s_SaveFailed.load() && s_SaveBytes.load() > 0) {
                    WriteAnnex(s_SaveSlot.load());  /* avant le commit natif, qui l'engage avec le point */
                    s_ClosedSlot.store(s_SaveSlot.load());
                } else if (tracked) {
                    Logging.Log("[botw-coop] savegames : schrijven van punt %d ONVOLLEDIG (%ld bytes)", s_SaveSlot.load(),
                                static_cast<long>(s_SaveBytes.load()));
                    EndSave();
                }
            }
        };
        HOOK_DEFINE_TRAMPOLINE(CommitHook) {
            static std::uint32_t Callback(const char* mount) {
                const auto result = Orig(mount);
                const int slot = s_ClosedSlot.exchange(-1);
                if (slot >= 0 && mount != nullptr && std::strcmp(mount, "save") == 0) {
                    if (result == 0) {
                        s_CommittedSlot.store(slot);
                        const auto n = s_Committed.fetch_add(1) + 1;
                        Logging.Log("[botw-coop] savegames : punt %d vastgelegd (%ld bytes, commit nr.%u)", slot,
                                    static_cast<long>(s_SaveBytes.load()), n);
                        /* Le point engage devient l'etat de reference : debits et credits qu'il porte sont confirmes. */
                        if (s_PendingRevision != 0)
                            PublishReport(true, s_PendingRevision, "point engage");
                    } else {
                        Logging.Log("[botw-coop] savegames : commit van punt %d MISLUKT (0x%x)", slot, result);
                    }
                    EndSave();
                }
                return result;
            }
        };
        HOOK_DEFINE_TRAMPOLINE(CreateFileHook) {
            static std::uint32_t Callback(const char* path, std::int64_t size) {
                char buf[0x320];
                bool mini = false;
                const char* mapped = Map(path, buf, sizeof(buf), true, &mini);
                const std::uint32_t result = mapped ? Orig(mapped, size) : SaveUnavailable;
                return mini ? 0 : result;
            }
        };
        HOOK_DEFINE_TRAMPOLINE(DeleteFileHook) {
            static std::uint32_t Callback(const char* path) {
                char buf[0x320];
                bool mini = false;
                const char* mapped = Map(path, buf, sizeof(buf), true, &mini);
                const std::uint32_t result = mapped ? Orig(mapped) : SaveUnavailable;
                return mini ? 0 : result;
            }
        };
        HOOK_DEFINE_TRAMPOLINE(GetEntryTypeHook) {
            static std::uint32_t Callback(int* out, const char* path) {
                char buf[0x320];
                const char* mapped = Map(path, buf, sizeof(buf));
                return mapped ? Orig(out, mapped) : SaveUnavailable;
            }
        };
        HOOK_DEFINE_TRAMPOLINE(OpenDirectoryHook) {
            static std::uint32_t Callback(DirectoryHandle* out, const char* path, int mode) {
                char buf[0x320];
                const char* mapped = Map(path, buf, sizeof(buf));
                return mapped ? Orig(out, mapped, mode) : SaveUnavailable;
            }
        };
        HOOK_DEFINE_TRAMPOLINE(CreateDirectoryHook) {
            static std::uint32_t Callback(const char* path) {
                char buf[0x320];
                bool mini = false;
                const char* mapped = Map(path, buf, sizeof(buf), true, &mini);
                const std::uint32_t result = mapped ? Orig(mapped) : SaveUnavailable;
                return mini ? 0 : result;
            }
        };
        HOOK_DEFINE_TRAMPOLINE(DeleteDirectoryRecursivelyHook) {
            static std::uint32_t Callback(const char* path) {
                char buf[0x320];
                bool mini = false;
                const char* mapped = Map(path, buf, sizeof(buf), true, &mini);
                const std::uint32_t result = mapped ? Orig(mapped) : SaveUnavailable;
                return mini ? 0 : result;
            }
        };
        HOOK_DEFINE_TRAMPOLINE(RenameFileHook) {
            static std::uint32_t Callback(const char* from, const char* to) {
                char a[0x320], b[0x320];
                bool mini = false;
                const char* source = Map(from, a, sizeof(a), true, &mini);
                const char* target = Map(to, b, sizeof(b), true, &mini);
                const std::uint32_t result = source && target ? Orig(source, target) : SaveUnavailable;
                return mini ? 0 : result;
            }
        };

        /* Het spel mag niet opslaan (uking::SaveSystem::isSaveBlocked, main+0xd4d09c) : automatisch, in het menu en in de wereld. */
        HOOK_DEFINE_TRAMPOLINE(SaveBlockedHook) {
            static bool Callback(std::uintptr_t system, bool camera) {
                return s_ReadOnly.load(std::memory_order_acquire) || Orig(system, camera);
            }
        };

        void MakeMiniFolders(const char* path) {
            char part[0x320];
            const std::size_t root = std::strlen(minigame_save::MiniRoot);
            for (std::size_t i = root; path[i] != '\0' && i < sizeof(part); i++)
                if (path[i] == '/') {
                    std::memcpy(part, path, i);
                    part[i] = '\0';
                    CreateDirectoryHook::Orig(part); /* bestaat hij al : ook goed */
                }
        }

        void PrepareMiniFile(const char* path) {
            int type = -1;
            if (GetEntryTypeHook::Orig(&type, path) != 0)
                CreateFileHook::Orig(path, 0);
        }

        /* Speldraad of het eerste openen van een save, nooit tijdens een opslag : het vastleggen geldt voor alles wat open stond. */
        bool RemoveMini() {
            int type = -1;
            if (GetEntryTypeHook::Orig(&type, minigame_save::MiniRoot) != 0)
                return true;
            const bool ok = DeleteDirectoryRecursivelyHook::Orig(minigame_save::MiniRoot) == 0 && s_Commit("save") == 0;
            Logging.Log("[botw-coop] minigame : %s %s", minigame_save::MiniRoot, ok ? "leeggemaakt" : "leegmaken MISLUKT");
            return ok;
        }

        /* ---- Premiere copie (appels directs aux fonctions d'origine, sans redirection) ---- */

        int s_Files = 0;
        std::int64_t s_Bytes = 0;
        std::uint8_t s_CopyBuf[64 * 1024];

        bool CopyFile(const char* from, const char* to, std::int64_t size) {
            if (CreateFileHook::Orig(to, size) != 0)
                return false;
            FileHandle in {}, out {};
            if (OpenFileHook::Orig(&in, from, OpenMode_Read) != 0)
                return false;
            if (OpenFileHook::Orig(&out, to, OpenMode_Write) != 0) {
                s_Close(in);
                return false;
            }
            bool ok = true;
            for (std::int64_t at = 0; ok && at < size;) {
                std::size_t want = static_cast<std::size_t>(size - at) < sizeof(s_CopyBuf) ? static_cast<std::size_t>(size - at) : sizeof(s_CopyBuf);
                std::size_t got = 0;
                ok = s_Read(&got, in, at, s_CopyBuf, want) == 0 && got == want
                    && s_Write(out, at, s_CopyBuf, got, WriteOption { 0 }) == 0;
                at += static_cast<std::int64_t>(got);
            }
            ok = ok && s_Flush(out) == 0;
            s_Close(in);
            s_Close(out);
            s_Files += ok;
            s_Bytes += ok ? size : 0;
            return ok;
        }

        /* Copie recursive de « from » (un dossier, sans « / » final) vers « to ». */
        bool CopyTree(const char* from, const char* to, int depth) {
            if (depth > 6)
                return false;
            DirectoryHandle dir {};
            const char* open = depth == 0 ? "save:/" : from; /* racine : « save:/ » */
            if (OpenDirectoryHook::Orig(&dir, open, OpenDirMode_All) != 0) {
                Logging.Log("[botw-coop] savegames : map %s onleesbaar", open);
                return false;
            }
            static DirectoryEntry entries[8][16]; /* une tranche par niveau */
            bool ok = true;
            while (ok) {
                std::int64_t n = 0;
                if (s_ReadDir(&n, entries[depth], dir, 16) != 0) {
                    ok = false;
                    break;
                }
                if (n <= 0)
                    break;
                for (std::int64_t i = 0; ok && i < n; i++) {
                    const DirectoryEntry& e = entries[depth][i];
                    if (depth == 0 && minigame_save::SkipSeed(e.m_Name))
                        continue;
                    char src[0x320], dst[0x320];
                    const int ns = std::snprintf(src, sizeof(src), "%s/%s", from, e.m_Name);
                    const int nd = std::snprintf(dst, sizeof(dst), "%s/%s", to, e.m_Name);
                    if (ns <= 0 || nd <= 0 || ns >= static_cast<int>(sizeof(src)) || nd >= static_cast<int>(sizeof(dst))) {
                        ok = false;
                        Logging.Log("[botw-coop] savegames : pad te lang onder %s", from);
                        break;
                    }
                    if (e.m_Type == 0)
                        ok = CreateDirectoryHook::Orig(dst) == 0 && CopyTree(src, dst, depth + 1);
                    else
                        ok = CopyFile(src, dst, e.m_Size);
                    if (!ok)
                        Logging.Log("[botw-coop] savegames : kopieren van %s mislukt", src);
                }
            }
            s_CloseDir(dir);
            return ok;
        }

        /* ---- Identite durable du profil coop (journal des transferts, PROF) ---- */
        constexpr const char* ProfilePath = "save:/coop/profile.id";
        char s_Profile[33] = {};
        std::atomic<bool> s_ProfileReady { false };

        bool IsHex32(const char* p) {
            for (int i = 0; i < 32; i++)
                if (!((p[i] >= '0' && p[i] <= '9') || (p[i] >= 'a' && p[i] <= 'f')))
                    return false;
            return true;
        }

        /* Lit save:/coop/profile.id, ou le cree (32 chiffres hexadecimaux tires du temps et d'adresses, hache).
           Appele par Seed, donc par le fil du jeu qui ouvre les sauvegardes, avant toute ecriture du jeu dans coop/.
           commit : engager la creation (sinon le commit de la premiere copie s'en charge). */
        void EnsureProfile(bool commit) {
            int type = -1;
            if (GetEntryTypeHook::Orig(&type, ProfilePath) == 0 && type == 1) {
                FileHandle in {};
                char buf[32];
                std::size_t got = 0;
                if (OpenFileHook::Orig(&in, ProfilePath, OpenMode_Read) == 0) {
                    const bool ok = s_Read(&got, in, 0, buf, sizeof(buf)) == 0 && got == sizeof(buf) && IsHex32(buf);
                    s_Close(in);
                    if (ok) {
                        std::memcpy(s_Profile, buf, 32);
                        s_ProfileReady.store(true, std::memory_order_release);
                        Logging.Log("[botw-coop] savegames : coop-profiel %.8s...", s_Profile);
                        return;
                    }
                }
                Logging.Log("[botw-coop] savegames : coop-profiel onleesbaar, transferlogboek inactief");
                return;  /* jamais d'ecrasement : un identifiant perdu romprait les transferts en cours */
            }
            coop::sha256::Hasher h;
            const auto now = coop::clock::NowUs();
            const auto here = reinterpret_cast<std::uintptr_t>(&type);
            const auto code = reinterpret_cast<std::uintptr_t>(&EnsureProfile);
            h.Update(&now, sizeof(now));
            h.Update(&here, sizeof(here));
            h.Update(&code, sizeof(code));
            char hex[65];
            h.FinishHex(hex);
            FileHandle out {};
            bool ok = CreateFileHook::Orig(ProfilePath, 32) == 0 && OpenFileHook::Orig(&out, ProfilePath, OpenMode_Write) == 0;
            if (ok) {
                ok = s_Write(out, 0, hex, 32, WriteOption { 0 }) == 0 && s_Flush(out) == 0;
                s_Close(out);
            }
            if (ok && commit)
                ok = s_Commit("save") == 0;
            if (!ok) {
                Logging.Log("[botw-coop] savegames : coop-profiel aanmaken onmogelijk, transferlogboek inactief");
                return;
            }
            std::memcpy(s_Profile, hex, 32);
            s_ProfileReady.store(true, std::memory_order_release);
            Logging.Log("[botw-coop] savegames : coop-profiel aangemaakt %.8s...", s_Profile);
        }


        /* ---- Annexe de transfert (voir plus haut) ---- */
        bool ReadSmallFile(const char* path, char* buf, std::size_t cap, std::size_t& got) {
            FileHandle in {};
            got = 0;
            if (OpenFileHook::Orig(&in, path, OpenMode_Read) != 0)
                return false;
            const bool ok = s_Read(&got, in, 0, buf, cap - 1) == 0;
            s_Close(in);
            buf[ok ? got : 0] = '\0';
            return ok;
        }

        bool WriteSmallFile(const char* path, const char* data, std::size_t size) {
            DeleteFileHook::Orig(path);  /* absent la premiere fois */
            FileHandle out {};
            if (CreateFileHook::Orig(path, static_cast<std::int64_t>(size)) != 0 || OpenFileHook::Orig(&out, path, OpenMode_Write) != 0)
                return false;
            const bool ok = s_Write(out, 0, data, size, WriteOption { 0 }) == 0 && s_Flush(out) == 0;
            s_Close(out);
            return ok;
        }

        void LoadRevisionMax() {
            static bool loaded = false;
            if (loaded)
                return;
            loaded = true;
            char buf[32];
            std::size_t got = 0;
            if (ReadSmallFile("save:/coop/revision.max", buf, sizeof(buf), got) && got > 0)
                s_RevisionMax = std::strtoull(buf, nullptr, 10);
        }

        char s_AnnexBuf[512 + MaxOwed * 17 + MaxMarkers * 128];

        void WriteAnnex(int slot) {
            s_PendingRevision = 0;
            if (!s_ProfileReady.load(std::memory_order_acquire) || slot < 0)
                return;
            LoadRevisionMax();
            const std::uint64_t revision = s_RevisionMax + 1;
            int len = 0;
            {
                /* Marqueurs figes a la demande de sauvegarde ; a defaut (demande non vue), la liste courante. */
                MarkerLock lock;
                const bool snap = s_SnapValid.load(std::memory_order_acquire);
                /* Kenmerk en wachtende beloningen staan achter de revisie : daar leest een oudere versie overheen. */
                static char extra[176 + MaxOwed * 17];
                extra[0] = '\0';
                int used = 0;
                for (int i = 0; i < 2; i++)
                    if (const auto mark = snap ? s_SnapKorokMark[i] : s_KorokMark[i]; mark != 0)
                        used += std::snprintf(extra + used, sizeof(extra) - used, "%s%08x", MarkNames[i], static_cast<unsigned>(mark));
                if (const World& world = snap ? s_SnapWorld : s_World; world.m_Id != 0)
                    used += std::snprintf(extra + used, sizeof(extra) - used, " wereld %016lx %x %x", static_cast<unsigned long>(world.m_Id),
                        static_cast<unsigned>(world.m_Progress.m_Real), static_cast<unsigned>(world.m_Progress.m_Flags));
                if (const Money& money = snap ? s_SnapMoney : s_Money; money.m_World != 0)
                    used += std::snprintf(extra + used, sizeof(extra) - used, " geld %016lx %d %d", static_cast<unsigned long>(money.m_World),
                        static_cast<int>(money.m_Net), static_cast<int>(money.m_Money));
                for (bool first = true; const std::uint64_t key : snap ? s_SnapOwed : s_Owed) {
                    if (key == 0)
                        continue;
                    used += std::snprintf(extra + used, sizeof(extra) - used, first ? " quest %016lx" : " %016lx", static_cast<unsigned long>(key));
                    first = false;
                }
                len = std::snprintf(s_AnnexBuf, sizeof(s_AnnexBuf), "COOPTX 1\nprofile %.32s\nrev %lu%s\n", s_Profile,
                                    static_cast<unsigned long>(revision), extra);
                const Marker* list = snap ? s_SnapMarkers : s_Markers;
                const int count = snap ? s_SnapCount : s_MarkerCount;
                for (int i = 0; i < count && len > 0 && len < static_cast<int>(sizeof(s_AnnexBuf)) - 130; i++)
                    len += std::snprintf(s_AnnexBuf + len, sizeof(s_AnnexBuf) - len, "%c %.32s %.47s %d %d %x %d %.8s\n", list[i].m_Kind,
                                         list[i].m_Id, list[i].m_Name[0] ? list[i].m_Name : "-", list[i].m_Count > 0 ? list[i].m_Count : 1,
                                         list[i].m_Value, list[i].m_ModFlags, list[i].m_ModValue, list[i].m_Party[0] ? list[i].m_Party : "-");
            }
            char path[64], max[32];
            std::snprintf(path, sizeof(path), "save:/coop/%d/coop_tx.txt", slot);
            const int maxLen = std::snprintf(max, sizeof(max), "%lu\n", static_cast<unsigned long>(revision));
            if (len <= 0 || !WriteSmallFile(path, s_AnnexBuf, static_cast<std::size_t>(len))
                    || !WriteSmallFile("save:/coop/revision.max", max, static_cast<std::size_t>(maxLen))) {
                Logging.Log("[botw-coop] transfers : bijlage van punt %d niet geschreven, dit punt krijgt een onbekende herkomst", slot);
                return;
            }
            s_RevisionMax = revision;
            s_PendingRevision = revision;
        }

        void ReadAnnex(int slot) {
            {
                MarkerLock lock;
                std::memset(s_KorokMark, 0, sizeof(s_KorokMark)); /* zonder leesbare bijlage : niet teruggezet */
                std::memset(s_Owed, 0, sizeof(s_Owed));
                s_KorokLoad++;
                s_Money = s_LoadedMoney = {};
                s_World = {}; /* zonder leesbare bijlage : hoort bij geen enkele wereld, dan vraagt de server het */
                s_WorldLoad++;
            }
            LoadRevisionMax();
            char path[64];
            std::snprintf(path, sizeof(path), "save:/coop/%d/coop_tx.txt", slot);
            std::size_t got = 0;
            const char* profile = s_ProfileReady.load(std::memory_order_acquire) ? s_Profile : nullptr;
            if (profile == nullptr || !ReadSmallFile(path, s_AnnexBuf, sizeof(s_AnnexBuf), got) || got == 0) {
                PublishReport(false, 0, "point charge sans annexe");
                return;
            }
            /* Analyse : en-tete, profil identique, revision, puis marqueurs ; tout ecart rend le point inconnu. */
            char* line = s_AnnexBuf;
            int index = 0;
            unsigned long revision = 0;
            unsigned marks[2] = {};
            World world;
            Money money;
            static std::uint64_t owed[MaxOwed];
            std::memset(owed, 0, sizeof(owed));
            static Marker parsed[MaxMarkers];
            int count = 0;
            bool ok = true;
            while (ok && line && *line) {
                char* next = std::strchr(line, '\n');
                if (next)
                    *next++ = '\0';
                if (index == 0)
                    ok = std::strcmp(line, "COOPTX 1") == 0;
                else if (index == 1)
                    ok = std::strncmp(line, "profile ", 8) == 0 && std::strlen(line + 8) == 32 && std::memcmp(line + 8, profile, 32) == 0;
                else if (index == 2)
                {
                    ok = std::sscanf(line, "rev %lu", &revision) == 1 && revision > 0;
                    for (int i = 0; i < 2; i++)
                        if (const char* mark = std::strstr(line, MarkNames[i]))
                            std::sscanf(mark + std::strlen(MarkNames[i]), "%8x", &marks[i]);
                    if (const char* mark = std::strstr(line, " wereld ")) {
                        const char* rest = nullptr;
                        unsigned real = 0, flags = 0;
                        if (world_rules::ReadId(mark + 8, world.m_Id, &rest) && std::sscanf(rest, " %8x %8x", &real, &flags) == 2)
                            world.m_Progress = { static_cast<int>(real), static_cast<int>(flags) };
                        else
                            world.m_Id = 0;
                    }
                    if (const char* mark = std::strstr(line, " geld ")) {
                        const char* rest = nullptr;
                        int net = 0, amount = 0;
                        if (world_rules::ReadId(mark + 6, money.m_World, &rest) && std::sscanf(rest, " %d %d", &net, &amount) == 2) {
                            money.m_Net = net;
                            money.m_Money = amount;
                        } else {
                            money.m_World = 0;
                        }
                    }
                    if (const char* list = std::strstr(line, " quest ")) {
                        list += 7;
                        for (std::uint64_t& key : owed) {
                            char* end = nullptr;
                            key = std::strtoull(list, &end, 16);
                            if (end == list)
                                break;
                            list = end;
                        }
                    }
                }
                else if (*line != '\0') {
                    /* « D|C <transfert> [<objet> [<quantite> <durabilite> <bonus hex> <valeur>]] » (formes plus courtes :
                       annexes des versions precedentes, un exemplaire sans durabilite ni bonus). */
                    const std::size_t rest = std::strlen(line + 2);
                    ok = count < MaxMarkers && (line[0] == 'D' || line[0] == 'C') && line[1] == ' ' && rest >= 32
                         && IsHex32(line + 2) && (rest == 32 || line[34] == ' ');
                    if (ok) {
                        Marker& m = parsed[count];
                        m = Marker {};
                        m.m_Kind = line[0];
                        std::memcpy(m.m_Id, line + 2, 32);
                        m.m_Id[32] = '\0';
                        m.m_Count = 1;
                        if (rest > 33) {
                            char name[64] = {}, party[16] = {};
                            int qty = 1, value = 0, modValue = 0;
                            unsigned flags = 0;
                            const int fields = std::sscanf(line + 35, "%63s %d %d %x %d %15s", name, &qty, &value, &flags, &modValue, party);
                            ok = fields >= 1 && std::strlen(name) < sizeof(m.m_Name) && (fields == 1 || fields == 5 || fields == 6)
                                 && qty > 0 && qty < 1000 && value >= 0;
                            if (ok && fields == 6 && std::strlen(party) == 8)
                                std::memcpy(m.m_Party, party, 9);
                            if (ok && std::strcmp(name, "-") != 0)
                                std::snprintf(m.m_Name, sizeof(m.m_Name), "%s", name);
                            if (ok && fields >= 5) {
                                m.m_Count = qty;
                                m.m_Value = value;
                                m.m_ModFlags = flags;
                                m.m_ModValue = modValue;
                            }
                        }
                        if (ok)
                            count++;
                    }
                }
                index++;
                line = next;
            }
            if (!ok || index < 3) {
                PublishReport(false, 0, "annexe illisible");
                return;
            }
            {
                MarkerLock lock;  /* l'etat du jeu est maintenant celui du point charge */
                s_MarkerCount = count;
                for (int i = 0; i < count; i++)
                    s_Markers[i] = parsed[i];
                s_KorokMark[0] = marks[0];
                s_KorokMark[1] = marks[1];
                std::memcpy(s_Owed, owed, sizeof(s_Owed));
                s_KorokLoad++;
                s_World = world;
                s_Money = s_LoadedMoney = money;
                s_WorldLoad++;
            }
            PublishReport(true, revision, "point charge");
        }

        /* Solde des marqueurs (docs/TRANSACTIONS_OBJETS.md) : un marqueur present dans l'annexe de tous les points existants
           ne peut plus etre contredit par un chargement ; le relais solde alors ce cote (TXS) et le marqueur peut quitter les
           sauvegardes suivantes (TXZ). Un point sans annexe lisible bloque tout solde. Fil SaveMgrThread. */
        char s_ScanBuf[sizeof(s_AnnexBuf)];

        void FindUniversalMarkers() {
            static Marker current[MaxMarkers];
            static bool universal[MaxMarkers];
            char party[sizeof(s_Party)];
            int count = 0;
            {
                MarkerLock lock;
                s_SettleCount = s_NextSettle = 0;
                if (s_Party[0] == '\0')
                    return;
                std::memcpy(party, s_Party, sizeof(party));
                for (int i = 0; i < s_MarkerCount; i++)
                    if (std::memcmp(s_Markers[i].m_Party, party, sizeof(party)) == 0)
                        current[count++] = s_Markers[i];
            }
            if (count == 0)
                return;
            for (int i = 0; i < count; i++)
                universal[i] = true;
            int slots = 0;
            for (int slot = 0; slot < 8; slot++) {
                char path[64];
                int type = -1;
                std::snprintf(path, sizeof(path), "save:/coop/%d/game_data.sav", slot);
                const auto result = GetEntryTypeHook::Orig(&type, path);
                if (result == PathNotFound)
                    continue;
                if (result != 0 || type != 1)
                    return;
                slots++;
                std::snprintf(path, sizeof(path), "save:/coop/%d/coop_tx.txt", slot);
                std::size_t got = 0;
                if (!ReadSmallFile(path, s_ScanBuf, sizeof(s_ScanBuf), got) || got == 0)
                    return;  /* point sans annexe : il pourrait etre recharge sans aucun marqueur */
                for (int i = 0; i < count; i++) {
                    if (!universal[i])
                        continue;
                    char needle[40];
                    std::snprintf(needle, sizeof(needle), "\n%c %.32s", current[i].m_Kind, current[i].m_Id);
                    universal[i] = std::strstr(s_ScanBuf, needle) != nullptr;
                }
            }
            if (slots == 0)
                return;
            MarkerLock lock;
            if (std::memcmp(party, s_Party, sizeof(party)) != 0)
                return;
            std::memcpy(s_SettleParty, party, sizeof(party));
            for (int i = 0; i < count; i++)
                if (universal[i])
                    s_Settle[s_SettleCount++] = current[i];
        }

        bool Seed() {
            int type = -1;
            const auto marker = GetEntryTypeHook::Orig(&type, "save:/coop/seeded");
            if (marker == 0 && type == 1) {
                Logging.Log("[botw-coop] savegames : coop-kopie al gemaakt, omleiding naar save:/coop/");
                EnsureProfile(true);
                RemoveMini(); /* achtergebleven na een crash ; save:/coop zelf is dan nog die van voor de minigame */
                return true;
            }
            if (marker != PathNotFound)
                return false;
            /* Le jeu distingue une copie incomplète d'une erreur de lecture ou d'un conflit de nom. */
            const auto directory = GetEntryTypeHook::Orig(&type, "save:/coop");
            if (directory != PathNotFound && (directory != 0 || type != 0 ||
                DeleteDirectoryRecursivelyHook::Orig("save:/coop") != 0))
                return false;
            if (CreateDirectoryHook::Orig("save:/coop") != 0) {
                Logging.Log("[botw-coop] savegames : save:/coop aanmaken onmogelijk");
                return false;
            }
            const bool ok = CopyTree("save:", "save:/coop", 0);
            if (ok)
                EnsureProfile(false);  /* engage avec la copie ci-dessous */
            if (!ok || CreateFileHook::Orig("save:/coop/seeded", 0) != 0 || s_Commit("save") != 0) {
                DeleteDirectoryRecursivelyHook::Orig("save:/coop");
                s_Commit("save");
                Logging.Log("[botw-coop] savegames : eerste kopie MISLUKT (%d bestanden gekopieerd)", s_Files);
                return false;
            }
            Logging.Log("[botw-coop] savegames : eerste kopie gemaakt (%d bestanden, %ld bytes), omleiding naar save:/coop/", s_Files, s_Bytes);
            return true;
        }

        template<typename Hook>
        bool HookByName(const char* mangled) {
            const auto addr = coop::dynsym::Find(mangled);
            if (addr == 0)
                return false;
            Hook::InstallAtPtr(addr);
            return true;
        }

    }

    void Install() {
#ifdef COOP_NO_SEPARATE_SAVE
        Logging.Log("[botw-coop] savegames : scheiding uitgeschakeld bij het compileren, gewone savegames");
        s_State.store(-1);
        return;
#else
        /* Les fonctions annexes d'abord : sans elles, aucun crochet n'est pose. */
        s_ReadDir  = reinterpret_cast<ReadDirFn>(coop::dynsym::Find("_ZN2nn2fs13ReadDirectoryEPlPNS0_14DirectoryEntryENS0_15DirectoryHandleEl"));
        s_CloseDir = reinterpret_cast<CloseDirFn>(coop::dynsym::Find("_ZN2nn2fs14CloseDirectoryENS0_15DirectoryHandleE"));
        s_Read     = reinterpret_cast<ReadFn>(coop::dynsym::Find("_ZN2nn2fs8ReadFileEPmNS0_10FileHandleElPvm"));
        s_Write    = reinterpret_cast<WriteFn>(coop::dynsym::Find("_ZN2nn2fs9WriteFileENS0_10FileHandleElPKvmRKNS0_11WriteOptionE"));
        s_Flush    = reinterpret_cast<FlushFn>(coop::dynsym::Find("_ZN2nn2fs9FlushFileENS0_10FileHandleE"));
        s_Close    = reinterpret_cast<CloseFn>(coop::dynsym::Find("_ZN2nn2fs9CloseFileENS0_10FileHandleE"));
        s_Commit   = reinterpret_cast<CommitFn>(coop::dynsym::Find("_ZN2nn2fs14CommitSaveDataEPKc"));
        static const char* const hooked[] = {
            "_ZN2nn2fs8OpenFileEPNS0_10FileHandleEPKci",
            "_ZN2nn2fs10CreateFileEPKcl",
            "_ZN2nn2fs10DeleteFileEPKc",
            "_ZN2nn2fs12GetEntryTypeEPNS0_18DirectoryEntryTypeEPKc",
            "_ZN2nn2fs13OpenDirectoryEPNS0_15DirectoryHandleEPKci",
            "_ZN2nn2fs15CreateDirectoryEPKc",
            "_ZN2nn2fs26DeleteDirectoryRecursivelyEPKc",
            "_ZN2nn2fs10RenameFileEPKcS2_",
        };
        int missing = (s_ReadDir == nullptr) + (s_CloseDir == nullptr) + (s_Read == nullptr) + (s_Write == nullptr)
                      + (s_Flush == nullptr) + (s_Close == nullptr) + (s_Commit == nullptr);
        for (const char* name : hooked)
            if (coop::dynsym::Find(name) == 0) {
                Logging.Log("[botw-coop] savegames : symbool niet gevonden %s", name);
                missing++;
            }
        if (missing != 0) {
            Logging.Log("[botw-coop] savegames : %d functie(s) niet gevonden, stop voor het openen van de savegames", missing);
            R_ABORT_UNLESS(SaveUnavailable);
            return;
        }
        HookByName<OpenFileHook>(hooked[0]);
        HookByName<CreateFileHook>(hooked[1]);
        HookByName<DeleteFileHook>(hooked[2]);
        HookByName<GetEntryTypeHook>(hooked[3]);
        HookByName<OpenDirectoryHook>(hooked[4]);
        HookByName<CreateDirectoryHook>(hooked[5]);
        HookByName<DeleteDirectoryRecursivelyHook>(hooked[6]);
        HookByName<RenameFileHook>(hooked[7]);
        /* Suivi des points engages : WriteFile, CloseFile et CommitSaveData, deja resolus ci-dessus. */
        WriteFileHook::InstallAtPtr(reinterpret_cast<std::uintptr_t>(s_Write));
        CloseFileHook::InstallAtPtr(reinterpret_cast<std::uintptr_t>(s_Close));
        CommitHook::InstallAtPtr(reinterpret_cast<std::uintptr_t>(s_Commit));
        /* Demandes de sauvegarde (1.9.0, Install n'est appele que pour cette version). */
        SaveRequestHookA::InstallAtOffset(SaveRequestA);
        SaveRequestHookB::InstallAtOffset(SaveRequestB);
        SaveBlockedHook::InstallAtOffset(SaveBlocked);
        Logging.Log("[botw-coop] savegames : 14 hooks geplaatst, coop-kopie bij het eerste openen van een savegame");
#endif
    }

    bool Active() {
        return s_State.load(std::memory_order_acquire) == 1;
    }

    void SetReadOnly(bool on) {
        if (on)
            RemoveMini();
        s_ReadOnly.store(on, std::memory_order_release);
        if (!on)
            RemoveMini();
    }

    bool ReadOnly() { return s_ReadOnly.load(std::memory_order_acquire); }

    const char* ProfileId() {
        return s_ProfileReady.load(std::memory_order_acquire) ? s_Profile : nullptr;
    }

    void SetParty(const char* sessionId) {
        MarkerLock lock;
        std::memset(s_Party, 0, sizeof(s_Party));
        if (sessionId != nullptr && std::strlen(sessionId) >= 8)
            std::memcpy(s_Party, sessionId, 8);
        s_NextSettle = 0;  /* une coupure a pu perdre un TXS ou sa réponse ; le relais est idempotent */
    }

    bool SameParty(const Marker& marker) {
        MarkerLock lock;
        return s_Party[0] != '\0' && std::memcmp(marker.m_Party, s_Party, 8) == 0;
    }

    bool AddMarker(char kind, const char* id, const char* name, int count, int value, std::uint32_t modFlags, std::int32_t modValue) {
        if ((kind != 'D' && kind != 'C') || id == nullptr || std::strlen(id) != 32 || !IsHex32(id) || s_Party[0] == '\0')
            return false;
        if (name != nullptr && (std::strlen(name) > 47 || std::strchr(name, ' ') || std::strchr(name, '\n')))
            return false;
        MarkerLock lock;
        for (int i = 0; i < s_MarkerCount; i++)
            if (s_Markers[i].m_Kind == kind && std::memcmp(s_Markers[i].m_Id, id, 32) == 0)
                return true;
        if (s_MarkerCount >= MaxMarkers)
            return false;
        s_Markers[s_MarkerCount].m_Kind = kind;
        std::memcpy(s_Markers[s_MarkerCount].m_Id, id, 32);
        s_Markers[s_MarkerCount].m_Id[32] = '\0';
        std::snprintf(s_Markers[s_MarkerCount].m_Name, sizeof(s_Markers[0].m_Name), "%s", name ? name : "");
        s_Markers[s_MarkerCount].m_Count = count > 0 ? count : 1;
        s_Markers[s_MarkerCount].m_Value = value;
        s_Markers[s_MarkerCount].m_ModFlags = modFlags;
        s_Markers[s_MarkerCount].m_ModValue = modValue;
        std::memcpy(s_Markers[s_MarkerCount].m_Party, s_Party, sizeof(s_Party));
        s_MarkerCount++;
        return true;
    }

    static bool RemoveMarkerImpl(char kind, const char* id, bool currentPartyOnly) {
        if (id == nullptr || std::strlen(id) != 32)
            return false;
        MarkerLock lock;
        for (int i = 0; i < s_MarkerCount; i++)
            if (s_Markers[i].m_Kind == kind && std::memcmp(s_Markers[i].m_Id, id, 32) == 0
                    && (!currentPartyOnly || (s_Party[0] != '\0' &&
                        std::memcmp(s_Markers[i].m_Party, s_Party, sizeof(s_Party)) == 0))) {
                for (int j = i + 1; j < s_MarkerCount; j++)
                    s_Markers[j - 1] = s_Markers[j];
                s_MarkerCount--;
                return true;
            }
        return false;
    }

    void RemoveMarker(char kind, const char* id) {
        RemoveMarkerImpl(kind, id, false);
    }

    bool ConfirmSettlement(char kind, const char* id) {
        return RemoveMarkerImpl(kind, id, true);
    }

    bool HasMarker(char kind, const char* id) {
        if (id == nullptr || std::strlen(id) != 32)
            return false;
        MarkerLock lock;
        for (int i = 0; i < s_MarkerCount; i++)
            if (s_Markers[i].m_Kind == kind && std::memcmp(s_Markers[i].m_Id, id, 32) == 0)
                return true;
        return false;
    }

    std::uint32_t KorokMark(std::uint32_t& load, int kind) {
        MarkerLock lock;
        load = s_KorokLoad;
        return s_KorokMark[kind];
    }

    bool SetKorokMark(std::uint32_t mark, std::uint32_t load, int kind) {
        MarkerLock lock;
        if (load != s_KorokLoad)
            return false;
        s_KorokMark[kind] = mark;
        return true;
    }

    std::uint64_t WorldMark(std::uint32_t& load, world_rules::Progress& progress) {
        MarkerLock lock;
        load = s_WorldLoad;
        progress = s_World.m_Progress;
        return s_World.m_Id;
    }

    bool SetWorldMark(std::uint64_t world, std::uint32_t load) {
        MarkerLock lock;
        if (load != s_WorldLoad)
            return false;
        s_World.m_Id = world;
        return true;
    }

    void SetWorldProgress(const world_rules::Progress& progress, std::uint32_t load) {
        MarkerLock lock;
        if (load == s_WorldLoad)
            s_World.m_Progress = progress;
    }

    void NewGame() {
        MarkerLock lock;
        s_World = {};
        s_Money = s_LoadedMoney = {};
        s_WorldLoad++;
    }

    void SetMoney(const Money& money) {
        MarkerLock lock;
        s_Money = money;
    }

    Money LoadedMoney() {
        MarkerLock lock;
        return s_LoadedMoney;
    }

    void SetOwed(const std::uint64_t* keys, int count) {
        MarkerLock lock;
        for (int i = 0; i < MaxOwed; i++)
            s_Owed[i] = i < count ? keys[i] : 0;
    }

    int ReadOwed(std::uint64_t (&out)[MaxOwed]) {
        MarkerLock lock;
        int count = 0;
        for (const std::uint64_t key : s_Owed)
            if (key != 0)
                out[count++] = key;
        return count;
    }

    bool ProvenanceKnown() {
        MarkerLock lock;
        return s_Report.m_Known;
    }

    bool SaveBusy() {
        const auto since = s_BusySinceUs.load(std::memory_order_acquire);
        if (since == 0)
            return false;
        /* Garde-fou : une sauvegarde sans ecriture de game_data.sav ne doit pas bloquer les transferts. */
        if (coop::clock::NowUs() - since > 60ull * 1000 * 1000) {
            Logging.Log("[botw-coop] savegames : verzoek zonder vastgelegd punt sinds 60 s, transfers vrijgegeven");
            EndSave();
            return false;
        }
        return true;
    }

    int TakeSettleCandidates(Marker* out, int max) {
        MarkerLock lock;
        if (std::memcmp(s_SettleParty, s_Party, sizeof(s_Party)) != 0)
            return 0;
        const int remaining = s_SettleCount - s_NextSettle;
        const int n = remaining < max ? remaining : max;
        for (int i = 0; i < n; i++)
            out[i] = s_Settle[s_NextSettle++];
        return n;
    }

    bool TakeLoadReport(LoadReport& out) {
        if (!s_ReportDirty.exchange(false, std::memory_order_acq_rel))
            return false;
        MarkerLock lock;
        out = s_Report;
        return true;
    }

    void ResendLoadReport() {
        MarkerLock lock;
        if (s_Report.m_Known || s_Report.m_Revision != 0 || s_Loaded.load() != 0)
            s_ReportDirty.store(true, std::memory_order_release);
    }

    SaveEvents ReadEvents() {
        return { s_Committed.load(), s_CommittedSlot.load(), s_Loaded.load(), s_LoadedSlot.load() };
    }

}
