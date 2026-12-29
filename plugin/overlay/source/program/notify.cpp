#include "notify.hpp"

#include "clip_text.hpp"
#include "clock.hpp"
#include "config.hpp"
#include "dialogue.hpp"
#include "flags.hpp"
#include "game.hpp"
#include "host_wait.hpp"
#include "key_icons.hpp"
#include "log_budget.hpp"
#include "tilt.hpp"
#include "tpa.hpp"
#ifdef COOP_DIALOGUE_TRACE
#include "cutscene.hpp"
#endif

#include "lib.hpp"
#include <lib/log/logger_mgr.hpp>
#include <lib/util/sys/modules.hpp>

#include <atomic>
#include <cstdint>
#include <cstdio>
#include <cstring>

namespace coop::notify {

    namespace {

        constexpr std::uintptr_t ShowInfo = 0xe7a780;   /* (int idx) */
        constexpr std::uintptr_t GetMessage = 0xe84870; /* int (const SafeString* file, const SafeString* label, MessageString* out) */
        constexpr int InfoIndex = 0x21;                 /* libelle « 0028 » (table main+0x1daa3b0) */
        constexpr std::uint64_t OverrideMs = 2000;
        constexpr std::uint64_t SpacingMs = 5000;       /* entre deux messages (3,5 s : de vorige banner liep nog, de tekst bleef staan) ;
                                                           na een gelukte vroege sluiting (CloseEarly) korter : GapAfterCloseMs */
        constexpr int MaxChars = BannerChars;

        /*
         * Informatiebanner sluiten voor zijn eigen tijd (1.9.0, gelezen in onze image van main) :
         * - main+0xe213c8 : [hoofdscherm + 0x3660] = het Information-deel ; vtable main+0x1cde098 (constructor
         *   main+0xda98b4), calc = vtable +0xc8 = main+0xdaa3fc, init = +0xc0 = main+0xdaa390 ;
         * - toestand +0x104 (basisklasse main+0x13eb788) : 1 In gevraagd, 5 In speelt, 7 staat stil, 2 Out gevraagd,
         *   6 Out speelt, 0 dicht ;
         * - teller +0x130 (huidige beeld, float), +0x134 vorige, +0x138 snelheid, +0x13c einde = 3 s * 30 = 90 beelden
         *   (init main+0xdaa390 -> main+0xe70e58), op 0 gezet bij elke nieuwe tekst (main+0xda9b50 -> main+0xe70e80) ;
         * - calc, in toestand 7 : main+0xe71004 telt op en is waar zodra de teller het einde passeert (of gelijk is) ;
         *   dan, als er niets wacht (+0x200 = 0), main+0xdaa2f8(info, 1) : toestand 2, Out speelt (12 beelden).
         * We zetten dus alleen de teller van ONZE banner op einde - 1 : het spel sluit hem zelf, langs zijn eigen weg,
         * bij de volgende calc. Het einde (+0x13c) is gedeeld door alle banners en blijft onaangeroerd. Nooit precies
         * op het einde zetten : vorige = einde en daarna voorbij het einde telt niet als passeren, dan bleef hij staan.
         */
        constexpr std::uintptr_t MainScreen = 0xe7a240;     /* () -> hoofdscherm of 0 */
        constexpr std::uintptr_t MainScreenInfo = 0x3660;  /* hoofdscherm -> Information-deel (main+0xe213c8) */
        constexpr std::uintptr_t InfoVtable = 0x1cde098;
        constexpr std::uintptr_t InfoState = 0x104;
        constexpr std::uintptr_t InfoTimerCur = 0x130;
        constexpr std::uintptr_t InfoTimerEnd = 0x13c;
        constexpr std::uintptr_t InfoShownIndex = 0x148;   /* indice van de getoonde banner */
        constexpr std::uintptr_t InfoQueued = 0x200;       /* aantal wachtende banners van het spel */
        constexpr std::uintptr_t InfoTextStage = 0x388;    /* 0 : tekst staat erin */
        constexpr int InfoStateShown = 7;
        constexpr std::uint64_t CloseAfterMs = 1800;       /* na het ophalen van onze tekst (In speelt dan) */
        constexpr std::uint64_t CloseGiveUpMs = 3000;      /* daarna niet meer proberen : het spel sluit hem zelf */
        constexpr std::uint64_t GapAfterCloseMs = 1700;    /* Out = 12 beelden : ook bij 8 beelden/s klaar */

        struct SafeString {
            std::uintptr_t m_Vtable;
            const char* m_Str;
        };
        /* Sortie de getMessage (main+0xf6a1b8 copie +0x0 et +0x8) : texte UTF-16 et nombre de caracteres. */
        struct MessageString {
            const char16_t* m_Text;
            std::uint32_t m_Length;
        };

        /* File simple : 8 messages, sous un verrou tournant (Post, Cancel et la lecture par OnFrame). Een
           ingetrokken bericht (Cancel) gaat meteen uit de rij, zodat het geen plaats bezet houdt. */
        constexpr int QueueSize = 8;
        struct Slot {
            char m_Text[MaxChars * 3 + 1];
            int m_Tag;
        };
        Slot s_Queue[QueueSize];
        std::atomic<int> s_Head { 0 }, s_Tail { 0 };
        std::atomic_flag s_Lock = ATOMIC_FLAG_INIT;
        /* Soort van het laatst getoonde bericht ; -1 als het is ingetrokken (dan niet opnieuw tonen). */
        std::atomic<int> s_ShownTag { TagNone };

        void Lock() {
            while (s_Lock.test_and_set(std::memory_order_acquire)) { }
        }
        void Unlock() {
            s_Lock.clear(std::memory_order_release);
        }

        /* Onder het slot : waar als er een bericht wacht. */
        bool WaitingLocked() {
            return s_Tail.load(std::memory_order_relaxed) != s_Head.load(std::memory_order_relaxed);
        }

        bool HasWaiting() {
            Lock();
            const bool waiting = WaitingLocked();
            Unlock();
            return waiting;
        }

        /* Volgende bericht uit de wachtrij halen (fil du jeu). */
        bool PopNext(char* out, std::size_t cap, int& tag) {
            Lock();
            const bool waiting = WaitingLocked();
            if (waiting) {
                const int tail = s_Tail.load(std::memory_order_relaxed);
                std::strncpy(out, s_Queue[tail].m_Text, cap - 1);
                out[cap - 1] = '\0';
                tag = s_Queue[tail].m_Tag;
                s_Tail.store((tail + 1) % QueueSize, std::memory_order_relaxed);
            }
            Unlock();
            return waiting;
        }

        char16_t s_Text[MaxChars + 1];
        char s_Shown[sizeof(Slot::m_Text)] = {};  /* dezelfde tekst in UTF-8 (UpdateShownText) */
        std::uint32_t s_TextLen = 0;
        std::atomic<std::uint64_t> s_OverrideUntil { 0 };
        /* Waar zodra het spel onze tekst echt heeft opgehaald. Anders toonde het de vorige tekst opnieuw
           (20-12-2026 : drie keer « Coop: verbonden ») : dan opnieuw proberen. */
        std::atomic<bool> s_Served { true };
        /* Tijdstip waarop het spel onze tekst voor het eerst ophaalde (GetMessageHook) ; OnFrame neemt het over. */
        std::atomic<std::uint64_t> s_ServedAt { 0 };
        std::atomic<std::uint64_t> s_CloseAt { 0 };  /* fil du jeu : wanneer onze banner vroeg dicht moet ; 0 : niets te doen */
        int s_Retries = 0;
        bool s_Retry = false;
        std::uint64_t s_NextShow = 0;
        std::uint64_t s_Extended = 0;  /* verlenging van de tussenpoos door een spelpauze (OnFrame) */
        bool s_Installed = false;

        std::uint32_t ToUtf16(const char* in, char16_t* out, int cap) {
            std::uint32_t n = 0;
            const auto* s = reinterpret_cast<const unsigned char*>(in);
            while (*s != 0 && n + 1 < static_cast<std::uint32_t>(cap)) {
                std::uint32_t c = *s++;
                if (c >= 0xe0 && s[0] != 0 && s[1] != 0) {
                    c = ((c & 0x0f) << 12) | ((s[0] & 0x3f) << 6) | (s[1] & 0x3f);
                    s += 2;
                } else if (c >= 0xc0 && s[0] != 0) {
                    c = ((c & 0x1f) << 6) | (s[0] & 0x3f);
                    s += 1;
                }
                out[n++] = static_cast<char16_t>(c);
            }
            out[n] = 0;
            return n;
        }

        /*
         * Les deux conditions de main+0xe7a790 (lu dans notre image de main) : sans elles, la
         * demande est ignoree et le message perdu. 1) main+0xe89ae0 : bit 4 de l'octet
         * [[main+0x1d67908]] + 0x64c31 doit etre a 0 ; 2) main+0xe7a240 (ecran principal) non nul.
         */
        bool BannerAvailable(std::uintptr_t base) {
            const auto got = *reinterpret_cast<const std::uintptr_t*>(base + 0x1d67908);
            const auto ui = got != 0 ? *reinterpret_cast<const std::uintptr_t*>(got) : 0;
            if (ui == 0 || ((*reinterpret_cast<const std::uint8_t*>(ui + 0x64c31) >> 4) & 1) != 0)
                return false;
            using MainScreenFn = std::uintptr_t (*)();
            return reinterpret_cast<MainScreenFn>(base + MainScreen)() != 0;
        }

        /* Fil du jeu. Onze banner vroeg laten sluiten (zie boven, MainScreenInfo). Waar als er niets meer te doen is
           (gesloten, al dicht, of opgegeven) ; onwaar : later opnieuw proberen (In speelt nog, tekst nog niet gezet). */
        bool CloseEarly(std::uintptr_t base, std::uint64_t now) {
            using MainScreenFn = std::uintptr_t (*)();
            const auto screen = reinterpret_cast<MainScreenFn>(base + MainScreen)();
            if (screen == 0 || !coop::game::CanReadMemory(screen + MainScreenInfo, sizeof(std::uintptr_t)))
                return now - s_CloseAt >= CloseGiveUpMs;
            const auto info = *reinterpret_cast<const std::uintptr_t*>(screen + MainScreenInfo);
            if (!coop::game::CanReadMemory(info, InfoTextStage + 1) ||
                *reinterpret_cast<const std::uintptr_t*>(info) != base + InfoVtable) {
                Logging.Log("[botw-coop] berichten : informatiebanner niet herkend, niet vroeg gesloten");
                return true;
            }
            const int state = *reinterpret_cast<const int*>(info + InfoState);
            const int index = *reinterpret_cast<const int*>(info + InfoShownIndex);
            const int queued = *reinterpret_cast<const int*>(info + InfoQueued);
            const auto stage = *reinterpret_cast<const std::uint8_t*>(info + InfoTextStage);
            auto* cur = reinterpret_cast<float*>(info + InfoTimerCur);
            const float end = *reinterpret_cast<const float*>(info + InfoTimerEnd);
            if (index != InfoIndex || queued != 0 || state == 0 || state == 2 || state == 6 || state == 4) {
                Logging.Log("[botw-coop] berichten : banner niet vroeg gesloten (toestand %d, indice 0x%x, %d wachtend)",
                    state, index, queued);
                return true;
            }
            if (state != InfoStateShown || stage != 0)
                return now - s_CloseAt >= CloseGiveUpMs;  /* In speelt nog */
            if (!(end > 1.0f && end < 10000.0f) || !(*cur >= 0.0f && *cur < end - 1.0f))
                return true;  /* al bijna aan het einde, of onverwachte waarden : het spel doet het zelf */
            const float before = *cur;
            *cur = end - 1.0f;
            if (s_NextShow > now + GapAfterCloseMs)
                s_NextShow = now + GapAfterCloseMs;
            Logging.Log("[botw-coop] berichten : banner vroeg gesloten (teller %.0f -> %.0f van %.0f beelden)",
                static_cast<double>(before), static_cast<double>(end - 1.0f), static_cast<double>(end));
            return true;
        }

        /* Het Information-deel als onze banner er rustig in staat en het spel zelf niets wil tonen ; anders 0. */
        std::uintptr_t StandingInfo(std::uintptr_t base) {
            using MainScreenFn = std::uintptr_t (*)();
            const auto screen = reinterpret_cast<MainScreenFn>(base + MainScreen)();
            if (screen == 0 || !coop::game::CanReadMemory(screen + MainScreenInfo, sizeof(std::uintptr_t)))
                return 0;
            const auto info = *reinterpret_cast<const std::uintptr_t*>(screen + MainScreenInfo);
            if (!coop::game::CanReadMemory(info, InfoTextStage + 1) || *reinterpret_cast<const std::uintptr_t*>(info) != base + InfoVtable
                || *reinterpret_cast<const int*>(info + InfoShownIndex) != InfoIndex || *reinterpret_cast<const int*>(info + InfoQueued) != 0
                || *reinterpret_cast<const int*>(info + InfoState) != InfoStateShown || *reinterpret_cast<const std::uint8_t*>(info + InfoTextStage) != 0)
                return 0;
            return info;
        }

        /* Fil du jeu. Onze banner laten staan : de teller terug naar het begin, zoals het spel bij een nieuwe tekst doet. */
        bool HoldOpen(std::uintptr_t base) {
            const auto info = StandingInfo(base);
            if (info != 0)
                *reinterpret_cast<float*>(info + InfoTimerCur) = 0.0f;
            return info != 0;
        }

        bool Is(const SafeString* s, const char* text) {
            return s != nullptr && s->m_Str != nullptr && std::strcmp(s->m_Str, text) == 0;
        }

        constexpr std::uintptr_t OpenConversation = 0x13e8d68;

        /* 1.9.0. Le résolveur reçoit la boîte concrète choisie par OpenConversation. */
        constexpr std::uintptr_t ResolveConversation = 0x13f3758;
        bool s_ResolvingConversation = false;
        std::uintptr_t s_OpeningPanel = 0;
        std::uintptr_t s_DialoguePanel = 0;

        /* Eigen tekst (OpenDialogue) : de oplosser zet de tekst {adres, lengte} op +0x3b8 en geeft hem met main+0x13f38f8 aan het
           venster. Dat doen wij daarna nog eens met de onze ; het venster leest hem pas later uit. */
        constexpr std::uintptr_t ConversationManager = 0x1e56288, ConversationOpen = 0x13e88f8, ShowText = 0x13f38f8, Panel_Text = 0x3b8;
        const char16_t* s_OwnText = nullptr;
        unsigned s_OwnLength = 0;

        HOOK_DEFINE_TRAMPOLINE(ResolveConversationHook) {
            static int Callback(void* panel, const SafeString* file, const SafeString* label) {
                const int result = Orig(panel, file, label);
                if (result == 0 && s_OwnText != nullptr) {
                    const auto text = reinterpret_cast<std::uintptr_t>(panel) + Panel_Text;
                    *reinterpret_cast<const char16_t**>(text) = s_OwnText;
                    *reinterpret_cast<std::uint32_t*>(text + 8) = s_OwnLength;
                    reinterpret_cast<void (*)(void*)>(exl::util::modules::GetTargetStart() + ShowText)(panel);
                    s_OwnText = nullptr;
                }
                if (result == 0 && s_ResolvingConversation)
                    s_OpeningPanel = reinterpret_cast<std::uintptr_t>(panel);
                return result;
            }
        };

#ifdef COOP_DIALOGUE_TRACE
        std::uint64_t s_LastLayoutTrace = 0;
        void TraceDialogueLayout() {
            if (!coop::cutscene::IsEventActive()) {
                s_DialoguePanel = 0;
                return;
            }
            const auto now = coop::clock::NowMs();
            if (s_DialoguePanel == 0 || now - s_LastLayoutTrace < 180 ||
                !coop::game::CanReadMemory(s_DialoguePanel, 0x608))
                return;
            // 13f38f8 lit la première zone de texte à +0x318. f55158 lit son curseur à +0x58.
            const auto box = *reinterpret_cast<const std::uintptr_t*>(s_DialoguePanel + 0x318);
            if (!coop::game::CanReadMemory(box, 0x70))
                return;
            const auto cursor = *reinterpret_cast<const std::uint16_t*>(box + 0x58);
            const auto length = *reinterpret_cast<const std::uint16_t*>(box + 0x5c);
            const auto* flags = reinterpret_cast<const std::uint8_t*>(box + 0x5e);
            const auto* state = reinterpret_cast<const int*>(s_DialoguePanel + 0x5f8);
            s_LastLayoutTrace = now;
            Logging.Log("[botw-coop] dialoog-layout : cursor=%u/%u vlaggen=%u,%u,%u keuze=%u status=%d,%d",
                cursor, length, flags[0], flags[1], flags[2], flags[3], state[0], state[3]);
        }
#endif

        bool IsDialogueBank(const SafeString* file, const SafeString* label) {
            constexpr char Prefix[] = "EventFlowMsg/";
            return file != nullptr && file->m_Str != nullptr && label != nullptr && label->m_Str != nullptr &&
                std::strncmp(file->m_Str, Prefix, sizeof(Prefix) - 1) == 0;
        }

#ifdef COOP_TEST_RUTA
        constexpr std::uintptr_t ShowDialogue = 0x13e9228;
        /* Dernier texte de dialogue journalise (fil du jeu ; getMessage est appele depuis l'interface). */
        char s_LastDialogue[160];
        std::uintptr_t s_LastDialogueCaller = 0;
        std::uint32_t s_DialogueLogs = 0;

        void NoteDialogueMessage(const char* file, const char* label, std::uintptr_t caller,
            const char* kind, std::uint32_t length = 0) {
            char key[160];
            std::size_t n = 0;
            for (const char* p = file; *p != 0 && n + 2 < sizeof(key); p++)
                key[n++] = *p;
            key[n++] = ':';
            for (const char* p = label; *p != 0 && n + 1 < sizeof(key); p++)
                key[n++] = *p;
            key[n] = '\0';
            const auto main = exl::util::GetMainModuleInfo().m_Text;
            const auto offset = caller >= main.m_Start && caller < main.m_Start + main.m_Size ? caller - main.m_Start : 0;
            if ((offset == s_LastDialogueCaller && std::strcmp(key, s_LastDialogue) == 0) || s_DialogueLogs >= 2000)
                return;
            std::memcpy(s_LastDialogue, key, n + 1);
            s_LastDialogueCaller = offset;
            s_DialogueLogs++;
            if (length == 0) {
                Logging.Log("[botw-coop] test : %s %s (nr.%u, aanroeper main+0x%lx)",
                    kind, key, s_DialogueLogs, static_cast<unsigned long>(offset));
            } else {
                Logging.Log("[botw-coop] test : %s %s (nr.%u, aanroeper main+0x%lx, grootte %u)",
                    kind, key, s_DialogueLogs, static_cast<unsigned long>(offset), length);
            }
        }

        /* Plusieurs demandes de bulles passent directement par le gestionnaire d'interface.
           Il renvoie 1 apres mise en file, ce qui permet de distinguer les refus natifs. */
        HOOK_DEFINE_TRAMPOLINE(ShowDialogueHook) {
            static int Callback(void* manager, const SafeString* file, const SafeString* label,
                void* actor, unsigned flags, float duration) {
                const int accepted = Orig(manager, file, label, actor, flags, duration);
                if (accepted == 1 && IsDialogueBank(file, label)) {
                    const auto caller = reinterpret_cast<std::uintptr_t>(__builtin_return_address(0));
                    NoteDialogueMessage(file->m_Str, label->m_Str, caller, "bulle de dialogue acceptee");
                }
                return accepted;
            }
        };
#endif

        /* Les actions lisant MessageId ouvrent cette boite via main+0x13f3758, leur resolveur de texte. */
        HOOK_DEFINE_TRAMPOLINE(OpenConversationHook) {
            static int Callback(void* manager, const SafeString* file, const SafeString* label,
                void* actor, unsigned closeOption, unsigned option1, unsigned option2, unsigned option3, float duration) {
                s_ResolvingConversation = true;
                s_OpeningPanel = 0;
                const int accepted = Orig(manager, file, label, actor, closeOption, option1, option2, option3, duration);
                s_ResolvingConversation = false;
                if (accepted == 1 && IsDialogueBank(file, label)) {
                    s_DialoguePanel = s_OpeningPanel;
                    if (!coop::dialogue::OnLocalLine(file->m_Str, label->m_Str, DialogueReveal()))
                        s_DialoguePanel = 0;
#ifdef COOP_DIALOGUE_TRACE
                    s_LastLayoutTrace = 0;
                    Logging.Log("[botw-coop] dialoog-layout : opening %s panel=%d", label->m_Str, s_DialoguePanel != 0);
#endif
#ifdef COOP_TEST_RUTA
                    const auto caller = reinterpret_cast<std::uintptr_t>(__builtin_return_address(0));
                    NoteDialogueMessage(file->m_Str, label->m_Str, caller, "boite principale acceptee");
#endif
                }
                return accepted;
            }
        };

        /* Vtable des SafeString du jeu, relevee au premier appel de getMessage (LookupMessage s'en sert). */
        std::atomic<std::uintptr_t> s_SafeStringVtable { 0 };

        HOOK_DEFINE_TRAMPOLINE(GetMessageHook) {
            static int Callback(const SafeString* file, const SafeString* label, MessageString* out) {
                if (file != nullptr && s_SafeStringVtable.load(std::memory_order_relaxed) == 0)
                    s_SafeStringVtable.store(file->m_Vtable, std::memory_order_relaxed);
                if (out != nullptr && coop::clock::NowMs() < s_OverrideUntil.load(std::memory_order_relaxed)
                    && Is(label, "0028") && Is(file, "LayoutMsg/MainScreen_00")) {
                    out->m_Text = s_Text;
                    out->m_Length = s_TextLen;
                    if (!s_Served.exchange(true, std::memory_order_relaxed))
                        s_ServedAt.store(coop::clock::NowMs(), std::memory_order_relaxed);
                    return 0;
                }
                const int result = Orig(file, label, out);
                /* « Bewegen » onderin beeld bij een kantelbord : er zijn drie zulke regels, allemaal met dezelfde tekst. */
                if (result == 0 && out != nullptr && Is(file, "LayoutMsg/SousaGuide_00") && (Is(label, "0011") || Is(label, "0023") || Is(label, "0028"))) {
                    static char16_t s_Guide[2][64];
                    static std::atomic<int> s_GuideNow { 0 };
                    char text[96];
                    if (coop::tilt::GuideText(text, sizeof(text))) {
                        char16_t* to = s_Guide[s_GuideNow.fetch_add(1, std::memory_order_relaxed) & 1];
                        out->m_Length = ToUtf16(text, to, 64);
                        out->m_Text = to;
                        static coop::log_budget::Budget s_Logs { 10 };
                        if (s_Logs.Allow())
                            Logging.Log("[botw-coop] kantelen : regel %s onderin beeld is nu \"%s\"", label->m_Str, text);
                    }
                }
#ifdef COOP_TEST_RUTA
                /* Correlater les recherches qui aboutissent avec la boite effectivement visible.
                   Deux appels du meme libelle par des chemins distincts restent observables. */
                if (result == 0 && out != nullptr && out->m_Text != nullptr && out->m_Length != 0 &&
                    IsDialogueBank(file, label)) {
                    const auto caller = reinterpret_cast<std::uintptr_t>(__builtin_return_address(0));
                    NoteDialogueMessage(file->m_Str, label->m_Str, caller, "message de dialogue", out->m_Length);
                }
#endif
                return result;
            }
        };

    }

    void Install() {
        GetMessageHook::InstallAtOffset(GetMessage);
        ResolveConversationHook::InstallAtOffset(ResolveConversation);
#ifdef COOP_TEST_RUTA
        ShowDialogueHook::InstallAtOffset(ShowDialogue);
#endif
        OpenConversationHook::InstallAtOffset(OpenConversation);
        s_Installed = true;
        Logging.Log("[botw-coop] berichten : hook geplaatst op main+0x%lx", GetMessage);
    }

    int DialogueReveal() {
        if (!coop::game::CanReadMemory(s_DialoguePanel, 0x320))
            return coop::dialogue::RevealUnknown;
        const auto box = *reinterpret_cast<const std::uintptr_t*>(s_DialoguePanel + 0x318);
        if (!coop::game::CanReadMemory(box, 0x5e))
            return coop::dialogue::RevealUnknown;
        const auto* text = *reinterpret_cast<const char16_t* const*>(box + 0x30);
        const auto cursor = *reinterpret_cast<const std::uint16_t*>(box + 0x58);
        const auto length = *reinterpret_cast<const std::uint16_t*>(box + 0x5c);
        if (length == 0 || length > 512 || !coop::game::CanReadMemory(reinterpret_cast<std::uintptr_t>(text), length * 2))
            return coop::dialogue::RevealUnknown;
        return coop::dialogue::RevealPermille(text, length, cursor);
    }

    /* Tekst van het spel (UTF-16, met balises) naar UTF-8. */
    static bool Decode(const MessageString& text, char* out, std::size_t cap, bool preserveLines, const char* effect) {
        out[0] = '\0';
        if (text.m_Text == nullptr || text.m_Length == 0 || text.m_Length > 512 ||
            !coop::game::CanReadMemory(reinterpret_cast<std::uintptr_t>(text.m_Text), text.m_Length * 2))
            return false;
        /* Texte MSBT en UTF-16. Les balises embarquent des parametres binaires, pas des caracteres. */
        std::size_t n = 0;
        for (std::uint32_t i = 0; i < text.m_Length;) {
            std::uint32_t c = text.m_Text[i++];
            if (c == 0)
                break;
            if (c == 0x0e || c == 0x0f) {
                const unsigned header = c == 0x0e ? 3 : 2;
                if (header > text.m_Length - i)
                    break;
                const unsigned tail = c == 0x0e ? (text.m_Text[i + 2] + 1u) / 2u : 0;
                /* Balise 2/7 in de naam van een gerecht : hier zet de tas het effect (main+0xe4cccc). */
                if (effect != nullptr && c == 0x0e && text.m_Text[i] == 2 && text.m_Text[i + 1] == 7) {
                    std::size_t length = std::strlen(effect);
                    if (n + length < cap) {
                        std::memcpy(out + n, effect, length);
                        n += length;
                    }
                }
                i += header + tail;
                continue;
            }
            if (c == '\r' || c == '\n') {
                if (preserveLines && c == '\r' && i < text.m_Length && text.m_Text[i] == '\n')
                    continue;
                c = preserveLines ? '\n' : ' ';
            } else if (c == '\t') {
                c = ' ';
            }
            if (c < 0x20 && c != '\n')
                continue;
            if (c >= 0xd800 && c <= 0xdfff) {
                if (c < 0xdc00 && i < text.m_Length && text.m_Text[i] >= 0xdc00 && text.m_Text[i] <= 0xdfff)
                    c = 0x10000 + (c - 0xd800) * 1024 + (text.m_Text[i++] - 0xdc00);
                else
                    c = 0xfffd;
            }
            const std::size_t need = c < 0x80 ? 1 : c < 0x800 ? 2 : c < 0x10000 ? 3 : 4;
            if (n + need >= cap)
                break;
            if (need == 1) {
                out[n++] = static_cast<char>(c);
            } else if (need == 2) {
                out[n++] = static_cast<char>(0xc0 | (c >> 6));
                out[n++] = static_cast<char>(0x80 | (c & 0x3f));
            } else if (need == 3) {
                out[n++] = static_cast<char>(0xe0 | (c >> 12));
                out[n++] = static_cast<char>(0x80 | ((c >> 6) & 0x3f));
                out[n++] = static_cast<char>(0x80 | (c & 0x3f));
            } else {
                out[n++] = static_cast<char>(0xf0 | (c >> 18));
                out[n++] = static_cast<char>(0x80 | ((c >> 12) & 0x3f));
                out[n++] = static_cast<char>(0x80 | ((c >> 6) & 0x3f));
                out[n++] = static_cast<char>(0x80 | (c & 0x3f));
            }
        }
        out[n] = '\0';
        return n > 0;
    }

    bool LookupMessage(const char* file, const char* label, char* out, std::size_t cap, bool preserveLines) {
        if (out == nullptr || cap == 0)
            return false;
        out[0] = '\0';
        const auto vtable = s_SafeStringVtable.load(std::memory_order_relaxed);
        if (!s_Installed || vtable == 0 || file == nullptr || label == nullptr)
            return false;
        const SafeString f {vtable, file}, l {vtable, label};
        MessageString text {nullptr, 0};
        return GetMessageHook::Orig(&f, &l, &text) == 0 && Decode(text, out, cap, preserveLines, nullptr);
    }

    /* Zelfde aanroep als main+0x1092b00, dat ook buiten een gebeurtenis een venster opent : geen acteur, alles nul. Rechtstreeks het
       origineel, zodat de partner er niets van merkt (dialogue::OnLocalLine). Bestand en label bestaan, alleen de tekst is de onze. */
    bool OpenDialogue(const char16_t* text, unsigned length) {
        const auto vtable = s_SafeStringVtable.load(std::memory_order_relaxed);
        if (!s_Installed || vtable == 0 || text == nullptr || length == 0)
            return false;
        const auto manager = *reinterpret_cast<void* const*>(exl::util::modules::GetTargetStart() + ConversationManager);
        if (manager == nullptr || IsDialogueOpen())
            return false;
        const SafeString file {vtable, "EventFlowMsg/SignboardWood"}, label {vtable, "Talk_Kanban_B-2_000"};
        s_OwnText = text;
        s_OwnLength = length;
        const int accepted = OpenConversationHook::Orig(manager, &file, &label, nullptr, 0, 0, 0, 0, 0.0f);
        const bool ours = s_OwnText == nullptr;
        s_OwnText = nullptr;
        return accepted == 1 && ours;
    }

    bool IsDialogueOpen() {
        return s_Installed && (reinterpret_cast<int (*)()>(exl::util::modules::GetTargetStart() + ConversationOpen)() & 1) != 0;
    }

    /* Zoals de tas : main+0xe84d90 zoekt de naam, main+0xe86510 het woord bij het effect van een gerecht. */
    static bool GameItemName(const char* actor, int effect, char* out, std::size_t cap) {
        constexpr std::uintptr_t ItemText = 0xe84d90;   /* int (const SafeString* actor, MessageString* out) ; altijd 1 */
        constexpr std::uintptr_t EffectText = 0xe86510; /* int (const SafeString* actor, int effect, TextBuffer* out) : lengte */
        struct TextBuffer {
            std::uintptr_t m_Vtable;   /* niet gebruikt door EffectText */
            char16_t* m_Text;
            std::int32_t m_Capacity;
        };
        const auto vtable = s_SafeStringVtable.load(std::memory_order_relaxed);
        if (!s_Installed || vtable == 0)
            return false;
        const auto base = exl::util::modules::GetTargetStart();
        const SafeString name {vtable, actor};
        char word[64] = {};
        if (effect > 0) {
            char16_t raw[64] = {};
            TextBuffer buffer {0, raw, 64};
            const int length = reinterpret_cast<int (*)(const SafeString*, int, TextBuffer*)>(base + EffectText)(&name, effect, &buffer);
            if (length > 0)
                Decode({raw, static_cast<std::uint32_t>(length < 64 ? length : 63)}, word, sizeof(word), false, nullptr);
        }
        MessageString text {nullptr, 0};
        reinterpret_cast<int (*)(const SafeString*, MessageString*)>(base + ItemText)(&name, &text);
        return Decode(text, out, cap, false, word);   /* onbekende naam : lege tekst */
    }

    static const char* NeutralItemName(const char* actor) {
        using coop::config::Tr;
        const auto starts = [&](const char* prefix) { return std::strncmp(actor, prefix, std::strlen(prefix)) == 0; };
        if (starts("Weapon_Bow_"))
            return Tr("boog", "bow");
        if (starts("Weapon_Shield_"))
            return Tr("schild", "shield");
        if (starts("Weapon_"))
            return Tr("wapen", "weapon");
        if (starts("Armor_"))
            return Tr("kledingstuk", "piece of clothing");
        return std::strstr(actor, "Arrow") != nullptr ? Tr("pijl", "arrow") : Tr("voorwerp", "item");
    }

    /* Staat het spel in een andere taal dan de mod ? Dan geen namen uit het spel in onze zinnen : anders twee talen door elkaar. */
    bool OtherLanguage() {
        static int s_Same = -1;
        if (char move[32]; s_Same < 0 && LookupMessage("LayoutMsg/AppHome_00", "0005", move, sizeof(move))) {
            s_Same = std::strcmp(move, coop::config::Tr("Bewegen", "Move")) == 0;
            Logging.Log("[botw-coop] berichten : mod in het %s, spel in %s taal", coop::config::Tr("Nederlands", "Engels"), s_Same ? "dezelfde" : "een andere");
        }
        return s_Same == 0;
    }

    const char* ItemName(const char* actor, int effect) {
        struct Known {
            char m_Actor[48];
            int m_Effect;
            char m_Name[96];
        };
        static Known s_Known[32] = {};
        static unsigned s_Next = 0;
        if (actor == nullptr || actor[0] == '\0')
            return NeutralItemName("");
        for (const Known& k : s_Known)
            if (k.m_Effect == effect && std::strcmp(k.m_Actor, actor) == 0)
                return k.m_Name;
        char name[sizeof(Known::m_Name)];
        if (const char* listed = OtherLanguage() ? coop::config::ItemNameFor(coop::flags::Crc32(actor)) : nullptr; listed != nullptr)
            return listed;
        if (!GameItemName(actor, effect, name, sizeof(name))) {
            const char* listed = coop::config::ItemNameFor(coop::flags::Crc32(actor));
            static coop::log_budget::Budget s_Logs { 20 }; /* een open vraag vraagt de naam elk beeld */
            if (s_Logs.Allow())
                Logging.Log("[botw-coop] berichten : het spel geeft geen naam voor %s, %s", actor, listed != nullptr ? "naam uit de lijst" : "algemene naam");
            return listed != nullptr ? listed : NeutralItemName(actor);
        }
        Known& k = s_Known[s_Next++ % 32];
        std::snprintf(k.m_Actor, sizeof(k.m_Actor), "%s", actor);
        k.m_Effect = effect;
        std::memcpy(k.m_Name, name, sizeof(name));
        return k.m_Name;
    }

    void Post(const char* text, int tag) {
        if (text == nullptr || text[0] == '\0')
            return;
        if (tag == TagExtra && !coop::config::g_ExtraMessages) {
            Logging.Log("[botw-coop] berichten : \"%s\" alleen in het logboek", text);
            return;
        }
        if (tag == TagNoPartner) {
            /* Speltest 21-12-2026 : « geen partner online » kwam twee keer (twee sticks, tpa en warp, en een herhaling). */
            static std::atomic<std::uint64_t> s_LastNoPartner { 0 };
            const std::uint64_t now = coop::clock::NowMs(), last = s_LastNoPartner.load(std::memory_order_relaxed);
            if (last != 0 && now - last < 10000)
                return;
            s_LastNoPartner.store(now, std::memory_order_relaxed);
        }
        char copy[sizeof(Slot::m_Text)], filled[256];
        if (std::strchr(text, '{') != nullptr) {   /* "({P})" : de knop of toets van deze speler */
            coop::key_icons::Fill(text, filled, sizeof(filled));
            text = filled;
        }
        ClipText(copy, sizeof(copy), text, MaxChars);
        bool duplicate = false, added = false;
        Lock();
        const int head = s_Head.load(std::memory_order_relaxed);
        for (int i = s_Tail.load(std::memory_order_relaxed); i != head; i = (i + 1) % QueueSize)
            if (s_Queue[i].m_Tag == tag && std::strcmp(s_Queue[i].m_Text, copy) == 0)
                duplicate = true;
        const int next = (head + 1) % QueueSize;
        const auto first = [](int t) { return t == TagTpaIn || t == TagGiveOffer || t == TagHostWait; };
        if (!duplicate && first(tag)) {
            /* Iemand wacht op ons antwoord : voor de gewone berichten, en nooit weg door een volle wachtrij (dan valt het
               laatste gewone bericht af). */
            Slot kept[QueueSize];
            int n = 0;
            const auto take = [&](bool question) {
                for (int i = s_Tail.load(std::memory_order_relaxed); i != head && n < QueueSize - 1; i = (i + 1) % QueueSize)
                    if (first(s_Queue[i].m_Tag) == question)
                        kept[n++] = s_Queue[i];
            };
            take(true);
            if (n < QueueSize - 1) {
                std::memcpy(kept[n].m_Text, copy, sizeof(copy));
                kept[n++].m_Tag = tag;
                added = true;
            }
            take(false);
            for (int i = 0; i < n; i++)
                s_Queue[i] = kept[i];
            s_Tail.store(0, std::memory_order_relaxed);
            s_Head.store(n, std::memory_order_release);
        } else if (!duplicate && next != s_Tail.load(std::memory_order_relaxed)) {
            std::memcpy(s_Queue[head].m_Text, copy, sizeof(copy));
            s_Queue[head].m_Tag = tag;
            s_Head.store(next, std::memory_order_release);
            added = true;
        }
        Unlock();
        if (added)
            Logging.Log("[botw-coop] berichten : \"%s\"", text);
        else
            Logging.Log("[botw-coop] berichten : \"%s\" %s", text, duplicate ? "staat al in de wachtrij, niet dubbel" : "niet getoond, wachtrij vol");
    }

    void Cancel(int tag) {
        if (tag == TagNone)
            return;
        int dropped = 0;
        Lock();
        const int head = s_Head.load(std::memory_order_relaxed);
        int keep = s_Tail.load(std::memory_order_relaxed);
        for (int i = keep; i != head; i = (i + 1) % QueueSize) {
            if (s_Queue[i].m_Tag == tag) {
                dropped++;
                continue;
            }
            if (keep != i)
                s_Queue[keep] = s_Queue[i];
            keep = (keep + 1) % QueueSize;
        }
        s_Head.store(keep, std::memory_order_release);
        int shown = tag;
        const bool wasShown = s_ShownTag.compare_exchange_strong(shown, -1, std::memory_order_relaxed);
        Unlock();
        if (dropped > 0 || wasShown)
            Logging.Log("[botw-coop] berichten : soort %d ingetrokken (%d uit de wachtrij%s)", tag, dropped,
                wasShown ? ", niet opnieuw tonen" : "");
    }

    bool IsShowing(int tag) {
        return s_CloseAt != 0 && s_ShownTag.load(std::memory_order_relaxed) == tag;
    }

    bool IsShowingAny() { return s_CloseAt != 0; }

    bool IsStanding(int tag) {
        return IsShowing(tag) && StandingInfo(exl::util::GetMainModuleInfo().m_Total.m_Start) != 0;
    }

    void UpdateShownText() {
        /* Zoals het spel zijn eigen tekst zet (main+0xe84940, layout op +0x20, "T_Text_00"), maar dan met UTF-8. */
        constexpr std::uintptr_t SetTextById = 0xe849a0, InfoLayout = 0x20;
        static char s_Last[96] = {};  /* voortgang die er nu staat ; leeg : de gewone tekst */
        const bool waiting = IsShowing(TagHostWait), standing = waiting || IsShowing(TagTpaIn);
        if (!standing)
            s_Last[0] = '\0';
        char hold[sizeof(s_Last)] = {};
        if (!standing)
            return;
        if (waiting)
            coop::host_wait::Text(hold, sizeof(hold));
        else if (!coop::tpa::HoldText(hold, sizeof(hold)))
            coop::tpa::PickText(hold, sizeof(hold), false);
        if (std::strcmp(hold, s_Last) == 0)
            return;
        const auto base = exl::util::GetMainModuleInfo().m_Total.m_Start;
        const auto info = StandingInfo(base);
        const auto vtable = s_SafeStringVtable.load(std::memory_order_relaxed);
        if (info == 0 || vtable == 0)
            return;
        const auto layout = *reinterpret_cast<const std::uintptr_t*>(info + InfoLayout);
        if (!coop::game::CanReadMemory(layout, sizeof(std::uintptr_t)))
            return;
        const SafeString id { vtable, "T_Text_00" }, text { vtable, hold[0] != '\0' ? hold : s_Shown };
        using SetTextFn = int (*)(std::uintptr_t, const SafeString*, const SafeString*);
        const int result = reinterpret_cast<SetTextFn>(base + SetTextById)(layout, &id, &text);
        static bool s_Logged = false;
        if (!s_Logged) {
            s_Logged = true;
            Logging.Log("[botw-coop] berichten : voortgang van het vasthouden in de staande banner (resultaat %d)", result);
        }
        std::memcpy(s_Last, hold, sizeof(s_Last));
    }

    void OnFrame() {
#ifdef COOP_DIALOGUE_TRACE
        TraceDialogueLayout();
#endif
        static std::uint64_t s_ReadySince = 0;
        if (!s_Installed || !coop::game::IsWorldReady()) {
            s_ReadySince = 0;
            return;
        }
        const std::uint64_t now = coop::clock::NowMs();
        /* Alleen onze eigen pauze (host weg) : de wereld staat stil, maar het hoofdscherm loopt door. Banners gaan dan gewoon
           open en ook weer dicht (gezien 23-12-2026 : de melding was na een paar seconden weg). */
        const bool hudRuns = coop::game::PauseReasons() == coop::game::PauseHostWait;
        if (s_ReadySince == 0)
            s_ReadySince = now;
        /* Pas dans les 12 premieres secondes en jeu : le « monde pret » du plugin arrive avant la fin du
           fondu au noir qui suit le chargement, et un bandeau demande pendant le fondu ne se voit pas
           (essais nt2 a nt4, NOTES 5.29). Valeur choisie d'apres ces essais. */
        /* Spelpauze (menu, aide) : de banner staat dan stil en blijft langer staan. De wachttijd tussen twee banners en
           het venster waarin het spel onze tekst ophaalt, tellen alleen speltijd (bloedmaanklok loopt), anders vroeg
           de volgende banner te vroeg en toonde het spel de vorige tekst opnieuw. Ten hoogste 60 s verlenging. */
        {
            static float s_SpaceMoon = -1.0f;
            static std::uint64_t s_SpaceRead = 0;
            if (now >= s_NextShow) {
                s_SpaceRead = 0;
                s_Extended = 0;
            } else if (now - s_SpaceRead >= 250) {
                if (coop::game::WorldState w; coop::game::ReadWorld(w)) {
                    if (s_SpaceRead != 0 && !hudRuns && w.m_BloodMoonTimer == s_SpaceMoon && s_Extended < 60000) {
                        const std::uint64_t dt = now - s_SpaceRead;
                        s_NextShow += dt;
                        s_Extended += dt;
                        if (s_CloseAt != 0)
                            s_CloseAt += dt;  /* de teller van de banner staat ook stil */
                        if (!s_Served.load(std::memory_order_relaxed))
                            s_OverrideUntil.fetch_add(dt, std::memory_order_relaxed);
                    }
                    s_SpaceMoon = w.m_BloodMoonTimer;
                }
                s_SpaceRead = now;
            }
        }
        /* Onze banner staat (tekst opgehaald) : na CloseAfterMs laten sluiten, zodat hij geen 3 s spelbeelden blijft
           (bij 20 a 30 fps onder Ryujinx 3 a 4,5 s, plus In en Out). */
        if (const auto served = s_ServedAt.exchange(0, std::memory_order_relaxed); served != 0)
            s_CloseAt = served + CloseAfterMs;
        if (s_CloseAt != 0 && now >= s_CloseAt) {
            const auto main = exl::util::GetMainModuleInfo().m_Total.m_Start;
            /* Een open teleportvraag blijft staan (de teller loopt 3 s) tot het antwoord, of tot er een ander bericht wacht. */
            const int shown = s_ShownTag.load(std::memory_order_relaxed);
            if ((shown == TagHostWait || (shown == TagTpaIn && !HasWaiting())) && HoldOpen(main))
                s_CloseAt = now + 1000;
            else if (CloseEarly(main, now))
                s_CloseAt = 0;
        }
        /* Vorige banner : tekst niet opgehaald (oude banner nog zichtbaar, het spel toonde de vorige tekst) :
           dezelfde tekst nog eens, pas na een volle tussenpoos, hoogstens twee keer, en niet als het bericht
           intussen is ingetrokken (beantwoorde teleportvraag : anders bleef die vraag terugkomen). */
        if (!s_Served.load(std::memory_order_relaxed) && now >= s_OverrideUntil.load(std::memory_order_relaxed)) {
            s_Served.store(true, std::memory_order_relaxed);
            if (s_ShownTag.load(std::memory_order_relaxed) < 0) {
                Logging.Log("[botw-coop] berichten : tekst niet opgehaald door het spel, bericht ingetrokken : niet opnieuw");
            } else if (s_Retries < 2) {
                s_Retries++;
                s_Retry = true;
                if (s_NextShow < now + SpacingMs)
                    s_NextShow = now + SpacingMs;
                Logging.Log("[botw-coop] berichten : tekst niet opgehaald door het spel, opnieuw (poging %d)", s_Retries);
            } else {
                Logging.Log("[botw-coop] berichten : tekst niet opgehaald door het spel, opgegeven");
            }
        }
        if (now < s_NextShow || now - s_ReadySince < 12000)
            return;
        if (s_Retry && s_ShownTag.load(std::memory_order_relaxed) < 0)
            s_Retry = false;
        if (!s_Retry && !HasWaiting())
            return;
        /* Jeu en pause (aide du jeu, menu) : le bandeau demande alors n'apparait pas (essai bw2 : don
           recu pendant l'aide « Change Bow », rien vu ensuite). Pause reperee au minuteur de lune de
           sang, qui avance en jeu et s'arrete en pause (journal de bw2 : 205,6 fige pendant l'aide).
           Au plus 120 s d'attente, au cas ou il ne bougerait plus pour une autre raison. */
        static float s_Moon = -1.0f;
        static std::uint64_t s_MoonMoved = 0, s_WaitSince = 0, s_MoonRead = 0;
        if (coop::game::WorldState w; coop::game::ReadWorld(w)) {
            /* Relu seulement quand un message (ou une nouvelle tentative) attend : une valeur ancienne ne prouve rien. */
            if (now - s_MoonRead > 200)
                s_Moon = -1.0f, s_MoonMoved = 0;
            s_MoonRead = now;
            if (s_Moon < 0.0f)
                s_Moon = w.m_BloodMoonTimer;
            else if (w.m_BloodMoonTimer != s_Moon) {
                s_Moon = w.m_BloodMoonTimer;
                s_MoonMoved = now;
            }
            if (s_WaitSince == 0)
                s_WaitSince = now;
            if (!hudRuns && now - s_MoonMoved > 300 && now - s_WaitSince < 120000)
                return;
        }
        s_WaitSince = 0;
        const auto base = exl::util::GetMainModuleInfo().m_Total.m_Start;
        if (!BannerAvailable(base)) {
            static std::uint64_t s_Busy = 0;
            if (s_Busy++ % 150 == 0)
                Logging.Log("[botw-coop] berichten : banner voorlopig niet beschikbaar, nieuwe poging (nr.%lu)", s_Busy);
            return;
        }
        if (s_Retry) {
            s_Retry = false;
            s_Served.store(false, std::memory_order_relaxed);
            s_OverrideUntil.store(now + OverrideMs, std::memory_order_relaxed);
            s_NextShow = now + SpacingMs;
            using ShowFn = void (*)(int);
            reinterpret_cast<ShowFn>(base + ShowInfo)(InfoIndex);
            Logging.Log("[botw-coop] berichten : banner opnieuw gevraagd (%u tekens)", s_TextLen);
            return;
        }
        char text[sizeof(Slot::m_Text)];
        int tag = TagNone;
        if (!PopNext(text, sizeof(text), tag))
            return;  /* intussen ingetrokken */
        s_ShownTag.store(tag, std::memory_order_relaxed);
        s_TextLen = ToUtf16(text, s_Text, MaxChars + 1);
        std::memcpy(s_Shown, text, sizeof(s_Shown));
        s_Retries = 0;
        s_Served.store(false, std::memory_order_relaxed);
        s_OverrideUntil.store(now + OverrideMs, std::memory_order_relaxed);
        s_NextShow = now + SpacingMs;
        using ShowFn = void (*)(int);
        reinterpret_cast<ShowFn>(base + ShowInfo)(InfoIndex);
        Logging.Log("[botw-coop] berichten : banner gevraagd (%u tekens)", s_TextLen);
    }

}
