#include "transfers.hpp"
#include "key_icons.hpp"
#include "mouse_input.hpp"
#include "trade_description.hpp"

#include "clip_text.hpp"
#include "clock.hpp"
#include "config.hpp"
#include "cutscene.hpp"
#include "game.hpp"
#include "gesture.hpp"
#include "item_share.hpp"
#include "net_probe.hpp"
#include "notify.hpp"
#include "players.hpp"
#include "quest_share.hpp"
#include "saves.hpp"
#include "seqvalue.hpp"
#include "session.hpp"
#include "tpa.hpp"

#include "lib.hpp"
#include <lib/log/logger_mgr.hpp>

#include <algorithm>
#include <cstdarg>
#include <cstdint>
#include <cstdio>
#include <cstring>

using coop::config::Tr;

namespace coop::transfers {

    namespace {

        /* ---- Files de lignes entre le fil reseau et le fil du jeu (un ecrivain, un lecteur chacune) ---- */
        template <std::uint32_t Size>
        struct LineQueue {
            char m_Lines[Size][176];
            std::atomic<std::uint32_t> m_Head { 0 }, m_Tail { 0 };

            bool Push(const char* text) {
                const auto h = m_Head.load(std::memory_order_relaxed);
                if (h - m_Tail.load(std::memory_order_acquire) >= Size)
                    return false;
                std::snprintf(m_Lines[h % Size], sizeof(m_Lines[0]), "%s", text);
                m_Head.store(h + 1, std::memory_order_release);
                return true;
            }
            bool Pop(char* out, std::size_t cap) {
                const auto t = m_Tail.load(std::memory_order_relaxed);
                if (t == m_Head.load(std::memory_order_acquire))
                    return false;
                std::snprintf(out, cap, "%s", m_Lines[t % Size]);
                m_Tail.store(t + 1, std::memory_order_release);
                return true;
            }
        };
        LineQueue<64> s_In, s_Out;
        /* Snel geven (GIVE, GIVK, GIVR, GIVD) : ook zonder logboek verzonden. Een ja op alles is al 48 regels in een beeld, een
           kwijtgeraakt antwoord laat de gever minuten wachten. */
        LineQueue<256> s_QuickOut;

        constexpr int MaterialType = 7;
        constexpr int MaxEntries = 32;
        constexpr std::uint64_t TradeChord = (1ull << 6) | (1ull << 7); /* L + R */
        constexpr std::uint64_t Accept = 1ull << 0, Decline = 1ull << 1, Reclaim = 1ull << 2;
        constexpr std::uint64_t ActionButtons = Accept | Decline | Reclaim;
        std::atomic<std::uint64_t> s_Pressed {0}, s_Actions {0};
        constexpr int ArrowType = 2, FoodType = 8;
        constexpr int MaxBatch = 99;         /* logboek */
        constexpr int MaxQuickBatch = 999;   /* per aanbod */
        /* Wat je kunt geven : wapens, bogen, pijlen, schilden, kleding (4, 5, 6), materialen en eten. */
        constexpr std::uint32_t GiveTypes = 0x7f | (1u << MaterialType) | (1u << FoodType);

        bool IsArmor(int type) {
            return type >= 4 && type <= 6;
        }

        bool Stackable(int type) {
            return type == MaterialType || type == ArrowType || type == FoodType;
        }

        /* Wat het spel maar een keer geeft of bij een proef hoort : Meesterzwaard, eenklapsknuppel, Lichtboog. */
        bool IsBound(const char* name) {
            for (const char* bound : { "Weapon_Sword_070", "Weapon_Sword_080", "Weapon_Sword_081", "Weapon_Sword_502",
                                       "Weapon_Sword_503", "Weapon_Bow_071" })
                if (std::strcmp(name, bound) == 0)
                    return true;
            return false;
        }

        /* Partner in de sessie (id van de relay), 0 als er niemand is. */
        int PartnerId() {
            return coop::session::g_Remote.Id();
        }

        enum class Role : std::uint8_t { None, Receiver };
        enum class Step : std::uint8_t {
            Idle,
            Offered,       /* dépôt disponible, aucun crédit avant le choix du joueur */
            Declined,      /* dépôt refusé dans cette session */
            Claiming,      /* receveur : TXC envoye */
            Credit,        /* receveur : attribue, objet a ajouter quand aucune sauvegarde n'est en cours */
            Done,
        };

        struct Entry {
            char m_Id[33] = {};
            char m_Name[48] = {};
            Role m_Role = Role::None;
            Step m_Step = Step::Idle;
            std::uint64_t m_SinceMs = 0;
            std::uint32_t m_LoadEpoch = 0;  /* points charges au moment de l'attribution (credit perime sinon) */
            std::uint64_t m_RetryAt = 0;
            bool m_OwnDeposit = false;
            bool m_BlockedShown = false;
            int m_Count = 1;                 /* materiau : quantite ; equipement : 1 */
            int m_Value = 0;                 /* equipement : durabilite (0 : materiau) */
            std::uint32_t m_ModFlags = 0;    /* equipement : bonus */
            std::int32_t m_ModValue = 0;
            int m_Type = -1;                 /* snel geven : soort ; kleding heeft in m_Value zijn kleur */
            coop::game::CookData m_Cook;     /* snel geven : gekookt gerecht */
            char m_Ingredients[coop::game::CookIngredients][48] = {};
        };
        Entry s_Entries[MaxEntries];

        const char* Label(const Entry& e) {
            return coop::notify::ItemName(e.m_Name, e.m_Cook.m_Effect);
        }

        /* what inkorten zodat de rest van het bericht (format met naam) nog in de banner past. */
        void FitBanner(char* what, const char* format, const char* name = nullptr) {
            const int rest = coop::TextLength(format) - 2 + (name != nullptr ? coop::TextLength(name) - 2 : 0);
            coop::ClipText(what, 128, what, std::max(12, coop::notify::BannerChars - rest));
        }

        /* Hetzelfde, met onze knoppen erin. Lange namen (L1+R1+rondje) : dan de korte zin, anders valt de naam van het voorwerp of 'nee' weg. */
        template <std::size_t N>
        void FitKeys(char* what, char (&format)[N], const char* text, const char* brief) {
            coop::key_icons::Fill(text, format, N);
            if (coop::TextLength(format) - 2 + std::min(coop::TextLength(what), 16) > coop::notify::BannerChars)
                coop::key_icons::Fill(brief, format, N);
            FitBanner(what, format);
        }

        bool ValidName(const char* s) {
            const std::size_t n = std::strlen(s);
            if (n == 0 || n > 47)
                return false;
            for (std::size_t i = 0; i < n; i++)
                if (!((s[i] >= 'a' && s[i] <= 'z') || (s[i] >= 'A' && s[i] <= 'Z') || (s[i] >= '0' && s[i] <= '9') || s[i] == '_'))
                    return false;
            return true;
        }

        bool ValidId(const char* s) {
            if (std::strlen(s) != 32)
                return false;
            for (int i = 0; i < 32; i++)
                if (!((s[i] >= '0' && s[i] <= '9') || (s[i] >= 'a' && s[i] <= 'f')))
                    return false;
            return true;
        }

        Entry* Find(const char* id) {
            for (Entry& e : s_Entries)
                if (e.m_Role != Role::None && std::strcmp(e.m_Id, id) == 0)
                    return &e;
            return nullptr;
        }

        Entry* Allocate(const char* id) {
            if (Entry* e = Find(id))
                return e;
            Entry* oldest = nullptr;
            for (Entry& e : s_Entries) {
                if (e.m_Role == Role::None) {
                    e = Entry {};
                    std::snprintf(e.m_Id, sizeof(e.m_Id), "%s", id);
                    return &e;
                }
                if ((e.m_Step == Step::Done || e.m_Step == Step::Declined) &&
                        (oldest == nullptr || e.m_SinceMs < oldest->m_SinceMs))
                    oldest = &e;
            }
            if (oldest == nullptr)
                return nullptr;
            *oldest = Entry {};
            std::snprintf(oldest->m_Id, sizeof(oldest->m_Id), "%s", id);
            return oldest;
        }

        bool Send(const char* fmt, const char* a, const char* b = "") {
            char line[176];
            std::snprintf(line, sizeof(line), fmt, a, b);
            return s_Out.Push(line);
        }

        /* Moment ou l'inventaire peut changer : monde charge, pas de cinematique, pas de sauvegarde en cours. */
        bool CanTouchInventory() {
            return coop::game::IsWorldReady() && !coop::cutscene::IsEventActive() && !coop::saves::SaveBusy();
        }

        constexpr int PouchLimit = 420;
        coop::game::PouchEntry s_Pouch[PouchLimit];

        /* Exemplaires de l'objet dans l'inventaire : pile d'un materiau, ou equipements de meme nom, durabilite et bonus. */
        int CountOf(const Entry& e) {
            const int n = coop::game::ReadPouch(s_Pouch, PouchLimit, GiveTypes);
            if (n < 0)
                return -1;
            int count = 0;
            for (int i = 0; i < n; i++) {
                const auto& p = s_Pouch[i];
                if (!p.m_InInventory || std::strcmp(p.m_Name, e.m_Name) != 0)
                    continue;
                if (coop::game::IsCooked(p.m_Type, p.m_Name))
                    count += p.m_Cook == e.m_Cook;
                else if (IsArmor(p.m_Type))
                    count += p.m_Value == e.m_Value;
                else if (Stackable(p.m_Type) && e.m_Value == 0)
                    count += p.m_Value;
                else if (!Stackable(p.m_Type) && e.m_Value > 0 && p.m_Value == e.m_Value && p.m_Bonus.m_Flags == e.m_ModFlags
                         && p.m_Bonus.m_Value == e.m_ModValue)
                    count++;
            }
            return count;
        }

        bool SameItem(const coop::game::PouchEntry& a, const coop::game::PouchEntry& b) {
            return std::strcmp(a.m_Name, b.m_Name) == 0 && a.m_Type == b.m_Type && a.m_Cook == b.m_Cook
                   && (Stackable(a.m_Type) || (a.m_Value == b.m_Value && a.m_Bonus.m_Flags == b.m_Bonus.m_Flags
                                                    && a.m_Bonus.m_Value == b.m_Bonus.m_Value));
        }

        /* Van een uitgeruste stapel (pijlen) blijft er altijd een over : het spel haalt een uitgerust voorwerp niet weg. */
        int GiveLimit(const coop::game::PouchEntry& p) {
            return p.m_Equipped && Stackable(p.m_Type) ? p.m_Value - 1 : p.m_Value;
        }

        bool CanExchange() {
            if (!g_Ledger.load(std::memory_order_acquire) || coop::saves::ProfileId() == nullptr) {
                coop::notify::Post(Tr("Ruilen kan niet: server zonder logboek", "Trading unavailable: server has no log"));
                return false;
            }
            if (!coop::saves::ProvenanceKnown()) {
                coop::notify::Post(Tr("Ruilen gepauzeerd: sla eerst het spel op", "Trading paused: save the game first"));
                return false;
            }
            return true;
        }

        /* Ajoute l'objet du transfert (pile ou equipement avec durabilite et bonus), verifie par relecture.
           Iets toegevoegd maar niet precies wat verwacht werd (andere duurzaamheid of bonus, deel van een stapel) :
           toch klaar, nooit opnieuw toevoegen (anders kwam er elke 2 s een wapen bij). */
        bool AddItems(Entry& e) {
            const auto now = coop::clock::NowMs();
            if (now < e.m_RetryAt)
                return false;
            e.m_RetryAt = now + 2000;
            const int before = CountOf(e);
            const bool cooked = coop::game::IsCooked(e.m_Type, e.m_Name);
            if (before >= 0 && (cooked || IsArmor(e.m_Type))) {
                /* Een stuk per keer : gelukt zodra de tas een voorwerp meer heeft. Dan nooit nog eens proberen, ook niet als
                   de kleur of een waarde niet klopt. */
                int b = -1, a = -1;
                if (cooked)
                    coop::game::AddCookedItem(e.m_Name, e.m_Cook, e.m_Ingredients, b, a);
                else if (coop::game::AddInventoryItem(e.m_Name, e.m_Value, b, a) && a > b)
                    coop::game::SetLastAddedValue(e.m_Name, e.m_Value);
                if (a > b) {
                    coop::game::SavePouchToGameData();
                    if (!cooked)
                        coop::item_share::MarkKnown(e.m_Name);  /* anders stuurt "kleding delen" hem meteen terug */
                    if (const int after = CountOf(e); after != before + 1)
                        Logging.Log("[botw-coop] geven : %s toegevoegd, maar niet precies gelijk (%d -> %d)", e.m_Name, before, after);
                    return true;
                }
            }
            const bool equipment = e.m_Value > 0;
            if (before >= 0 && !cooked && !IsArmor(e.m_Type) && (equipment || before + e.m_Count <= 999)) {
                int b = -1, a = -1;
                const coop::game::WeaponBonus bonus { e.m_ModFlags, e.m_ModValue };
                std::uintptr_t known[32];
                const int knownN = equipment ? coop::game::ListPouchWeapons(e.m_Name, known, 32) : 0;
                const int sameBefore = knownN;  /* equipement : exemplaires de ce nom, toutes durabilites */
                const bool called = coop::game::AddInventoryItem(e.m_Name, equipment ? e.m_Value : e.m_Count, b, a,
                                                                 equipment ? &bonus : nullptr);
                const int after = called ? CountOf(e) : before;
                if (called && after == before + e.m_Count) {
                    coop::game::SavePouchToGameData();
                    return true;
                }
                if (called && equipment && knownN >= 0 && knownN < 32) {
                    std::uintptr_t now2[33];
                    const int sameAfter = coop::game::ListPouchWeapons(e.m_Name, now2, 33);
                    if (sameAfter > sameBefore) {
                        int oldValue = -1;
                        const bool patched = coop::game::PatchPouchWeapon(e.m_Name, known, knownN, e.m_Value, bonus, oldValue);
                        coop::game::SavePouchToGameData();
                        Logging.Log("[botw-coop] transfers : %s toegevoegd met duurzaamheid %d in plaats van %d, %s", e.m_Name,
                                    oldValue, e.m_Value, patched ? "rechtgezet" : "niet rechtgezet (wel ontvangen)");
                        return true;
                    }
                }
                if (called && after > before) {
                    coop::game::SavePouchToGameData();
                    Logging.Log("[botw-coop] transfers : gedeeltelijke toevoeging van %s (%d -> %d, verwacht +%d), niet opnieuw",
                                e.m_Name, before, after, e.m_Count);
                    return true;
                }
            }
            if (!e.m_BlockedShown) {
                e.m_BlockedShown = true;
                coop::notify::Post(Tr("Voorwerp wacht · maak plek in inventaris", "Item waiting · make room in inventory"));
                Logging.Log("[botw-coop] transfers : %.8s in de wacht (%s x%d, aanwezig %d)", e.m_Id, e.m_Name, e.m_Count, before);
            }
            return false;
        }

        void Credit(Entry& e) {
            if (coop::clock::NowMs() < e.m_RetryAt)
                return;
            if (coop::saves::HasMarker('C', e.m_Id)) {  /* attribution recue deux fois : deja credite */
                e.m_Step = Step::Done;
                return;
            }
            /* Un point a ete charge depuis l'attribution : le relais a remis l'objet en depot (essai tx3) ; on attend
               sa nouvelle offre au lieu de crediter sur une attribution perimee. */
            if (e.m_LoadEpoch != coop::saves::ReadEvents().m_Loaded) {
                Logging.Log("[botw-coop] transfers : toewijzing %.8s verouderd door een laadbeurt, nieuwe claim verwacht", e.m_Id);
                e = Entry {};
                return;
            }
            if (!coop::saves::AddMarker('C', e.m_Id, e.m_Name, e.m_Count, e.m_Value, e.m_ModFlags, e.m_ModValue)) {
                if (!e.m_BlockedShown) {
                    e.m_BlockedShown = true;
                    coop::notify::Post(Tr("Ruil bewaard op server · logboek vol", "Trade kept on server · log full"));
                }
                e.m_RetryAt = coop::clock::NowMs() + 2000;
                return;
            }
            if (!AddItems(e)) {
                coop::saves::RemoveMarker('C', e.m_Id);
                return;
            }
            Logging.Log("[botw-coop] transfers : %s ontvangen (transfer %.8s), geleverd bij de volgende savegame", e.m_Name, e.m_Id);
            char msg[192];
            char what[128];
            DescribeItem(what, sizeof(what), Label(e), e.m_Count, e.m_Value, e.m_ModFlags, e.m_ModValue, coop::config::g_English);
            std::snprintf(msg, sizeof(msg), e.m_OwnDeposit ? Tr("Teruggenomen: %s", "Taken back: %s") : Tr("Ontvangen: %s", "Received: %s"), what);
            coop::notify::Post(msg);
            e.m_Step = Step::Done;
        }

        Entry* FirstOffer(bool own) {
            Entry* first = nullptr;
            for (Entry& e : s_Entries)
                if (e.m_Step == Step::Offered && e.m_OwnDeposit == own && (first == nullptr || e.m_SinceMs < first->m_SinceMs))
                    first = &e;
            return first;
        }

        void Claim(Entry& e) {
            if (Send("TXC %.32s\n", e.m_Id)) {
                e.m_Step = Step::Claiming;
                e.m_LoadEpoch = coop::saves::ReadEvents().m_Loaded;
                e.m_RetryAt = coop::clock::NowMs() + 1500;
                Logging.Log("[botw-coop] transfers : %s %.8s", e.m_OwnDeposit ? "terugnemen gevraagd" : "aanbod geaccepteerd", e.m_Id);
            }
        }

        void ChooseOffer(std::uint64_t action) {
            if (!CanExchange())
                return;
            Entry* e = FirstOffer(action == Reclaim);
            if (e == nullptr) {
                coop::notify::Post(action == Reclaim ? Tr("Niets om terug te nemen", "Nothing to take back") : Tr("Geen aanbod in afwachting", "No pending offer"));
                return;
            }
            if (action == Decline) {
                if (!Send("TXN %.32s\n", e->m_Id))
                    return;
                e->m_Step = Step::Declined;
                coop::notify::Post(Tr("Aanbod geweigerd · gever kan het terugnemen", "Offer declined · giver can take it back"));
                Logging.Log("[botw-coop] transfers : aanbod %.8s geweigerd door de speler", e->m_Id);
            } else if (!e->m_OwnDeposit || coop::saves::HasMarker('D', e->m_Id)) {
                Claim(*e);
            } else {
                coop::notify::Post(Tr("Deze save bevat het aanbod niet", "This save doesn't have the offer"));
            }
        }

        /* ---- Snel geven : het aanbod gaat meteen naar de partner, zonder save en zonder logboek ----
         *  gever     : GIVE <nr> <type> <naam> <aantal> <duurz.> <bonus hex> <bonuswaarde> ; het voorwerp blijft nog in
         *              zijn inventaris (anders gaf een save laden tijdens het wachten het voorwerp dubbel) ;
         *              Voor een gekookt gerecht gaat eerst GIVK <nr> <kwarten> <duur> <prijs> <effect> <sterkte> [ingredienten] ;
         *  ontvanger : banner, linker stick 1,5 s ingedrukt houden (of L+R+A) -> GIVR <gever> <nr> 1, rechter stick (of L+R+B) ->
         *              GIVR <gever> <nr> 0. Tijdens een teleportvraag zijn de sticks eerst voor die vraag ;
         *  gever     : op GIVR 1 binnen 60 s -> voorwerp uit de inventaris, dan GIVD <nr> <ontvanger> 1 (de ontvanger
         *              voegt het dan pas toe) ; op nee, na 60 s, of als de partner weggaat vervalt het aanbod
         *              (GIVD <nr> 0 0 bij verlopen, of als het voorwerp er niet meer is).
         *  De relay zet het id van de afzender voor elke regel. Pas na GIVD 1 krijgt de ontvanger het voorwerp :
         *  een te laat ja geeft geen dubbel voorwerp.
         *  Kan de relay post bewaren (mail::g_Cap), dan vervangt GIVO <nr> dat besluit : de gever stuurt het als het
         *  voorwerp er nog is, en haalt nog niets weg. De relay legt de gift vast en geeft allebei een opdracht die blijft
         *  staan tot hij in een save staat : GIVX (toevoegen) en GIVT (weghalen). GIVF <nr> = gaat niet door, niets
         *  veranderd. Wie er ook wegvalt, het voorwerp raakt niet kwijt. */
        /* Bundel (tot 5 voorwerpen in een keer) : gewone losse aanbiedingen, met in het volgnummer bundel x 64 + plek x 8 +
           aantal - 1. De ontvanger ziet ze als een vraag en zegt een keer ja ; elk voorwerp blijft apart veilig. */
        constexpr int MaxBundle = 5;
        constexpr int QuickSlots = 48;
        /* 22-12-2026 : na 60 s vervielen er vier van de tien, omdat elk aanbod een eigen vraag was. Nu staat alles van
           dezelfde speler in een vraag en is er ruim tijd. De ontvanger wacht langer : de gever besluit. */
        constexpr std::uint64_t QuickTimeoutMs = 300000, QuickOfferMs = 330000;
        constexpr std::uint64_t QuickDebitMs = 40000;   /* na het ja : korter dan de ontvanger op ons besluit wacht (oudere versie : 60 s) */
        constexpr std::uint64_t QuickAcceptMs = 120000; /* ontvanger : zo lang na zijn ja ; de gever hapert misschien */
        constexpr std::uint64_t OfferRepeatMs = 15000;  /* de vraag komt terug zolang er geen antwoord is */
        enum class QStep : std::uint8_t { Free, Sent, Agreed, Commit, Return, Decided, Take, Offered, Accepting, Credit };
        struct Quick {
            Entry m_Item;                  /* naam, aantal, duurzaamheid, bonus ; m_RetryAt / m_BlockedShown voor AddItems ;
                                              m_LoadEpoch : laadbeurten bij het aanbieden */
            std::uint32_t m_SaveEpoch = 0; /* gever : opgeslagen punten bij het afschrijven */
            QStep m_Step = QStep::Free;
            int m_Type = 0;
            int m_Peer = 0;                /* gever : ontvanger-partner bij verzenden ; ontvanger : gever */
            std::uint32_t m_Serial = 0;
            std::uint64_t m_SinceMs = 0;
            std::uint64_t m_AliveMs = 0;   /* laatste antwoord op een ander aanbod van dezelfde speler : dit wacht nog op zijn beurt */
            bool m_Shown = false;          /* ontvanger : banner getoond */
            std::uint64_t m_ShownAt = 0;
            bool m_Fits = false;           /* ontvanger : hier is plek voor (QuickAnswer) */
            bool m_Yes = false;            /* ontvanger : ja gezegd in het menu, gaat weg zodra het menu dicht is */
            bool m_HeldShown = false;      /* gever : al gezegd dat het voorwerp eerst terug moet */
            char m_From[sizeof(coop::net_probe::PlayerName)] = {};          /* naam van de andere speler, voor de banners */
            std::uint64_t m_Mail = 0;      /* Take, Credit : opdracht van de relay, melden als het gebeurd is */
        };
        Quick s_Quick[QuickSlots];
        std::uint32_t s_QuickBundle = 0;
        std::atomic<bool> s_QuickReset { false };  /* fil reseau -> fil du jeu : verbinding verbroken */

        /* Gever, stap Commit : GIVD <nr> <ontvanger> 1 staat in de wachtrij. Het voorwerp is pas weg als de regel echt
           naar de relay gaat (PopQuickOutgoing) ; gooit OnDisconnect hem weg, dan krijgt de gever het terug (anders was
           het voor allebei kwijt). Fil reseau -> fil du jeu, een schrijver. */
        struct SerialRing {
            static constexpr std::uint32_t Size = 64;
            std::uint32_t m_Items[Size] = {};
            std::atomic<std::uint32_t> m_Head { 0 }, m_Tail { 0 };
            void Push(std::uint32_t v) {
                const auto h = m_Head.load(std::memory_order_relaxed);
                if (h - m_Tail.load(std::memory_order_acquire) >= Size)
                    return;  /* kan niet : hoogstens QuickSlots open */
                m_Items[h % Size] = v;
                m_Head.store(h + 1, std::memory_order_release);
            }
            bool Pop(std::uint32_t& v) {
                const auto t = m_Tail.load(std::memory_order_relaxed);
                if (t == m_Head.load(std::memory_order_acquire))
                    return false;
                v = m_Items[t % Size];
                m_Tail.store(t + 1, std::memory_order_release);
                return true;
            }
        };
        SerialRing s_CommitSent, s_CommitDropped;

        /* Regel "GIVD <nr> <ontvanger> 1" : het volgnummer, anders 0. */
        std::uint32_t CommitSerial(const char* line) {
            unsigned serial = 0;
            int receiver = 0, answer = 0, end = 0;
            if (std::sscanf(line, "GIVD %u %d %d%n", &serial, &receiver, &answer, &end) == 3 && answer == 1 && receiver > 0
                    && (line[end] == '\n' || line[end] == '\0'))
                return serial;
            return 0;
        }

        /* "@<ontvanger> " ervoor : dan weet de netwerkdraad voor wie hij is (QuickReceiver haalt het eraf). */
        void QuickSend(const char* fmt, ...) __attribute__((format(printf, 1, 2)));
        void QuickSend(const char* fmt, ...) {
            char line[176];
            va_list args;
            va_start(args, fmt);
            std::vsnprintf(line, sizeof(line), fmt, args);
            va_end(args);
            if (!s_QuickOut.Push(line))
                Logging.Log("[botw-coop] geven : wachtrij vol, regel niet verzonden: %.40s", line);
        }

        /* details : ook bonus en duurzaamheid (de vraag aan de ontvanger). De andere berichten : alleen naam en aantal. */
        void QuickDescribe(const Quick& q, char* out, std::size_t cap, bool details = false) {
            DescribeItem(out, cap, Label(q.m_Item), q.m_Item.m_Count, !details || IsArmor(q.m_Type) ? 0 : q.m_Item.m_Value,
                         q.m_Item.m_ModFlags, q.m_Item.m_ModValue, coop::config::g_English);
        }

        /* Ook net na het sluiten : het inventarisscherm mag niet meer lopen als er een voorwerp verdwijnt. */
        bool MenuOpen() {
            return (coop::game::PauseReasons() & coop::game::PauseMenu) != 0
                   || coop::clock::NowMs() - g_InventoryMs.load(std::memory_order_relaxed) < 500;
        }

        /* Bericht in het open menu (partner_ui.cpp, onderaan) ; banners komen pas als de wereld weer loopt. */
        char s_MenuSay[288] = {};
        std::uint64_t s_MenuSayUntil = 0;

        void SayInMenu(const char* text) {
            std::snprintf(s_MenuSay, sizeof(s_MenuSay), "%s", text);
            s_MenuSayUntil = coop::clock::NowMs() + 4000;
        }

        void Say(const char* text) {
            SayInMenu(text);
            coop::notify::Post(text);
        }

        /* "3 × Appel", "3 × Appel en 1 × Eikel", "3 × Appel en nog 4" */
        void AddToList(char* out, std::size_t cap, int index, int total, const char* what) {
            const std::size_t n = std::strlen(out);
            if (index == 0)
                std::snprintf(out, cap, "%s", what);
            else if (index == 1 && total == 2)
                std::snprintf(out + n, cap - n, "%s%s", Tr(" en ", " and "), what);
            else if (index == 1)
                std::snprintf(out + n, cap - n, Tr(" en nog %d", " and %d more"), total - 1);
        }

        Quick* QuickFree() {
            for (Quick& q : s_Quick)
                if (q.m_Step == QStep::Free)
                    return &q;
            return nullptr;
        }

        bool IsOwn(const Quick& q) {
            return q.m_Step >= QStep::Sent && q.m_Step <= QStep::Take;
        }

        int BundleSize(const Quick& q) {
            return static_cast<int>(q.m_Serial & 7u) + 1;
        }

        bool SameBundle(const Quick& a, const Quick& b) {
            return a.m_Step != QStep::Free && b.m_Step != QStep::Free && a.m_Peer == b.m_Peer && IsOwn(a) == IsOwn(b)
                   && a.m_Serial >> 6 == b.m_Serial >> 6;
        }

        /* Alles wat dezelfde speler nu aanbiedt, is een vraag : een keer ja en het komt allemaal. */
        bool SameQuestion(const Quick& a, const Quick& b) {
            return a.m_Step == QStep::Offered && b.m_Step == QStep::Offered && a.m_Peer == b.m_Peer && a.m_Yes == b.m_Yes;
        }

        /* Voor een bericht over q : het voorwerp, of "de voorwerpen" bij de laatste van een bundel. Onwaar : er loopt nog
           een ander deel van dezelfde bundel, dan nog niets zeggen. */
        bool BundleDescribe(const Quick& q, char* out, std::size_t cap) {
            if (BundleSize(q) == 1) {
                QuickDescribe(q, out, cap);
                return true;
            }
            for (const Quick& o : s_Quick)
                if (&o != &q && SameBundle(o, q))
                    return false;
            std::snprintf(out, cap, "%s", Tr("de voorwerpen", "the items"));
            return true;
        }

        Quick* QuickFind(bool giver, int peer, std::uint32_t serial) {
            for (Quick& q : s_Quick) {
                if (q.m_Step == QStep::Free || q.m_Serial != serial)
                    continue;
                if (IsOwn(q) == giver && (giver || q.m_Peer == peer))
                    return &q;
            }
            return nullptr;
        }

        /* Aanbiedingen komen een voor een in beeld. Wie er op een antwoordt, is dus nog bezig met de rij : de volgende krijgen
           weer de volle tijd (sessie 22-12-2026 : van tien na elkaar verliepen er vier voor ze in beeld waren). */
        void QuickStillWaiting(bool giver, int peer) {
            for (Quick& q : s_Quick)
                if (q.m_Peer == peer && q.m_Step == (giver ? QStep::Sent : QStep::Offered))
                    q.m_AliveMs = coop::clock::NowMs();
        }

        bool QuickExpired(const Quick& q, std::uint64_t now) {
            const auto from = std::max(q.m_SinceMs, q.m_AliveMs);
            return now > from && now - from >= (IsOwn(q) ? QuickTimeoutMs : QuickOfferMs); /* from kan later in dit beeld gezet zijn dan now */
        }

        /* Oudste aanbod van de partner waarop nog geen antwoord is gegeven. */
        Quick* QuickFirstOffer() {
            Quick* first = nullptr;
            for (Quick& q : s_Quick)
                if (q.m_Step == QStep::Offered && !q.m_Yes && (first == nullptr || q.m_SinceMs < first->m_SinceMs))
                    first = &q;
            return first;
        }

        /* Gever : het voorwerp uit de inventaris halen, het exacte wapen (niet uitgerust, zelfde duurzaamheid en bonus) of
           een deel van de stapel. Onwaar : niets veranderd (niet meer aanwezig, of teruggezet). */
        bool QuickDebit(const Entry& e, bool& held) {
            held = false;
            const bool menu = MenuOpen();
            if (menu || IsArmor(e.m_Type) || Stackable(e.m_Type)) {   /* een stapel in een keer, ook 999 stuks */
                coop::game::PouchEntry want;
                std::snprintf(want.m_Name, sizeof(want.m_Name), "%s", e.m_Name);
                want.m_Type = e.m_Type;
                want.m_Value = e.m_Value;
                want.m_Bonus = { e.m_ModFlags, e.m_ModValue };
                want.m_Cook = e.m_Cook;
                const auto result = coop::game::TakePouchItem(want, e.m_Count, !menu);
                held = result == coop::game::TakeResult::Held;
                if (result == coop::game::TakeResult::Taken && menu)
                    g_InventoryChanged.store(true, std::memory_order_release);
                return result == coop::game::TakeResult::Taken;
            }
            const coop::game::WeaponBonus bonus { e.m_ModFlags, e.m_ModValue };
            const int before = CountOf(e);
            std::uintptr_t target = 0;
            if (before < 1 || ((target = coop::game::FindPouchWeapon(e.m_Name, e.m_Value, bonus)) == 0
                               && (target = coop::game::FindPouchWeapon(e.m_Name, e.m_Value, bonus, true)) == 0))
                return false;
            int b = -1, a = -1;
            const bool removed = coop::game::RemoveInventoryItem(e.m_Name, target, b, a);
            const int after = CountOf(e);
            const bool ok = removed && after == before - 1;
            if (!ok) {
                /* Alleen terugzetten als het echt weg is. */
                if (after >= 0 && after < before)
                    coop::game::AddInventoryItem(e.m_Name, e.m_Value, b, a, &bonus);
                Logging.Log("[botw-coop] geven : verwijdering van %s niet bevestigd (%d -> %d)", e.m_Name, before, after);
            }
            if (removed)
                coop::game::SavePouchToGameData();
            return ok;
        }

        /* Aanbod van ons vervalt voor het afschrijven : het voorwerp is nooit weg geweest. */
        void QuickKept(Quick& q, const char* format) {
            char what[128], msg[192];
            if (BundleDescribe(q, what, sizeof(what))) {
                std::snprintf(msg, sizeof(msg), format, what);
                Say(msg);
            }
            q = Quick {};
        }

        /* Al aangeboden aantal van dit voorwerp : dat ligt nog in de inventaris. */
        int OfferedCount(const Entry& e) {
            int offered = 0;
            for (const Quick& o : s_Quick)
                if ((o.m_Step == QStep::Sent || o.m_Step == QStep::Agreed || o.m_Step == QStep::Decided || o.m_Step == QStep::Take)
                        && std::strcmp(o.m_Item.m_Name, e.m_Name) == 0
                        && o.m_Item.m_Value == e.m_Value && o.m_Item.m_ModFlags == e.m_ModFlags && o.m_Item.m_ModValue == e.m_ModValue
                        && o.m_Item.m_Cook == e.m_Cook)
                    offered += o.m_Item.m_Count;
            return offered;
        }

        /* Hoeveel er nu weg kan : van een uitgeruste stapel blijft er een over. Een uitgerust wapen telt mee (dat moet eerst
           af). -1 : tas niet leesbaar. */
        int Takeable(const Entry& e) {
            const int count = CountOf(e);
            if (count <= 0 || !Stackable(e.m_Type) || coop::game::IsCooked(e.m_Type, e.m_Name))
                return count;
            const int n = coop::game::ReadPouch(s_Pouch, PouchLimit, 1u << e.m_Type);
            for (int i = 0; i < n; i++)
                if (s_Pouch[i].m_InInventory && s_Pouch[i].m_Equipped && std::strcmp(s_Pouch[i].m_Name, e.m_Name) == 0)
                    return count - 1;
            return n < 0 ? -1 : count;
        }

        /* Volgnummer van het eerste voorwerp van een nieuwe bundel ; steeds onder 2^31 (relay). */
        std::uint32_t NewBundle(int size) {
            if (s_QuickBundle == 0)
                s_QuickBundle = static_cast<std::uint32_t>(coop::clock::NowMs() % 16000000u);
            return ++s_QuickBundle * 64u + static_cast<std::uint32_t>(size - 1);
        }

        /* Een voorwerp aanbieden ; onwaar : niets veranderd. what : beschrijving voor de berichten. */
        bool QuickOffer(int partner, const coop::game::PouchEntry& item, int count, std::uint32_t serial, char (&what)[128]) {
            const bool cooked = coop::game::IsCooked(item.m_Type, item.m_Name);
            const bool stack = Stackable(item.m_Type) && !cooked;
            Quick* q = QuickFree();
            if (!coop::net_probe::Online(partner) || q == nullptr)
                return false;
            Entry e;
            std::snprintf(e.m_Name, sizeof(e.m_Name), "%.47s", item.m_Name);
            e.m_Type = item.m_Type;
            e.m_Count = stack ? count : 1;
            if (cooked) {
                e.m_Cook = item.m_Cook;
                coop::game::ReadIngredients(item.m_Item, e.m_Ingredients);
            } else if (!stack) {
                e.m_Value = item.m_Value;
                if (!IsArmor(item.m_Type)) {
                    e.m_ModFlags = item.m_Bonus.m_Flags;
                    e.m_ModValue = item.m_Bonus.m_Value;
                }
            }
            const int have = CountOf(e) - (stack ? item.m_Value - GiveLimit(item) : 0);
            if (e.m_Count < 1 || have < e.m_Count)
                return false;
            /* Wat al aangeboden is, ligt nog in de inventaris : niet nog eens aanbieden. */
            if (const int left = have - OfferedCount(e); left < e.m_Count) {
                char msg[96];
                std::snprintf(msg, sizeof(msg), left < 1 ? Tr("Al aangeboden · wacht op ja", "Already offered · awaiting yes")
                                                         : Tr("Nog %d over · de rest is al aangeboden", "%d left · the rest is already offered"), left);
                Say(msg);
                return false;
            }
            *q = Quick {};
            q->m_Item = e;
            q->m_Type = item.m_Type;
            q->m_Peer = partner;
            q->m_Serial = serial;
            q->m_SinceMs = coop::clock::NowMs();
            q->m_Item.m_LoadEpoch = coop::saves::ReadEvents().m_Loaded;
            q->m_Step = QStep::Sent;
            std::snprintf(q->m_From, sizeof(q->m_From), "%s", coop::net_probe::Name(partner).c);
            std::snprintf(q->m_Item.m_Id, sizeof(q->m_Item.m_Id), "geef%u", q->m_Serial);
            if (cooked) {
                char line[160];
                std::size_t n = std::snprintf(line, sizeof(line), "GIVK %u %d %d %d %d %d", serial, e.m_Cook.m_Hearts,
                                              e.m_Cook.m_Seconds, e.m_Cook.m_Price, e.m_Cook.m_Effect, e.m_Cook.m_Level);
                for (const auto& ingredient : e.m_Ingredients)
                    if (ValidName(ingredient) && n + 2 + std::strlen(ingredient) < sizeof(line))
                        n += std::snprintf(line + n, sizeof(line) - n, " %s", ingredient);
                QuickSend("%s\n", line);
            }
            QuickSend("@%d GIVE %u %d %s %d %d %x %d\n", partner, q->m_Serial, q->m_Type, e.m_Name, e.m_Count, e.m_Value, e.m_ModFlags, e.m_ModValue);
            Logging.Log("[botw-coop] geven : aanbod %u aan J%d: %s x%d (duurzaamheid %d, bonus %x/%d)", q->m_Serial, partner,
                        e.m_Name, e.m_Count, e.m_Value, e.m_ModFlags, e.m_ModValue);
            QuickDescribe(*q, what, sizeof(what));
            return true;
        }

        void SayOffered(int to, const char* list) {
            const char* format = Tr("%s voor %s · wacht op ja", "%s for %s · awaiting yes");
            const auto name = coop::net_probe::Name(to);
            char what[128], msg[288];
            std::snprintf(what, sizeof(what), "%s", list);
            FitBanner(what, format, name.c);
            std::snprintf(msg, sizeof(msg), format, what, name.c);
            Say(msg);
        }

        /* ---- Geven vanuit het inventarismenu (menu_give.cpp) : keuzes als aanbod versturen ---- */
        struct PickQueue {
            static constexpr std::uint32_t Size = 16;
            MenuPick m_Items[Size];
            std::atomic<std::uint32_t> m_Head { 0 }, m_Tail { 0 };
        };
        PickQueue s_Picks;   /* draad van het menu -> speldraad */

        /* Wat samen in een aanbod gaat : de keuzes die er nu liggen. */
        struct BasketItem {
            coop::game::PouchEntry m_Item;
            int m_Count = 0;
        };
        BasketItem s_Basket[MaxBundle];
        int s_BasketCount = 0;
        int s_BasketTo = 0;    /* alles in een aanbod is voor een speler */

        void BasketSend() {
            const int total = s_BasketCount;
            s_BasketCount = 0;
            int free = 0;
            for (const Quick& q : s_Quick)
                free += q.m_Step == QStep::Free;
            if (free < total) {
                Say(Tr("Te veel cadeaus tegelijk · even wachten", "Too many gifts at once · wait a bit"));
                return;
            }
            const std::uint32_t serial = NewBundle(total);
            char list[192] = {};
            int sent = 0;
            for (int i = 0; i < total; i++) {
                char what[128];
                if (QuickOffer(s_BasketTo, s_Basket[i].m_Item, s_Basket[i].m_Count, serial + static_cast<std::uint32_t>(i) * 8u, what))
                    AddToList(list, sizeof(list), sent++, total, what);
            }
            if (sent > 0)
                SayOffered(s_BasketTo, list);
        }

        void BasketAdd(const MenuPick& pick) {
            const auto& item = pick.m_Item;
            const char* refusal = !coop::net_probe::Online(pick.m_To) ? Tr("Geven kan niet: partner niet verbonden", "Can't give: partner not connected")
                                                   : WhyNotGive(item);
            if (refusal != nullptr) {
                SayInMenu(refusal);
                return;
            }
            const bool stack = Stackable(item.m_Type) && !coop::game::IsCooked(item.m_Type, item.m_Name);
            if (s_BasketCount > 0 && pick.m_To != s_BasketTo)
                BasketSend();
            s_BasketTo = pick.m_To;
            BasketItem* slot = nullptr;
            for (int i = 0; i < s_BasketCount && slot == nullptr; i++)
                if (stack ? SameItem(s_Basket[i].m_Item, item) : s_Basket[i].m_Item.m_Item == item.m_Item)
                    slot = &s_Basket[i];
            if (slot == nullptr) {
                if (s_BasketCount == MaxBundle)
                    BasketSend();
                slot = &s_Basket[s_BasketCount++];
                slot->m_Count = 0;
            }
            slot->m_Item = item;
            slot->m_Count = std::min(slot->m_Count + pick.m_Count, MaxGive(item));
            char list[192] = {}, what[128], msg[288];
            for (int i = 0; i < s_BasketCount; i++) {
                const auto& b = s_Basket[i];
                const bool weapon = !Stackable(b.m_Item.m_Type) && !IsArmor(b.m_Item.m_Type);
                DescribeItem(what, sizeof(what), coop::notify::ItemName(b.m_Item.m_Name, b.m_Item.m_Cook.m_Effect), b.m_Count, weapon ? b.m_Item.m_Value : 0,
                             weapon ? b.m_Item.m_Bonus.m_Flags : 0, weapon ? b.m_Item.m_Bonus.m_Value : 0, coop::config::g_English);
                AddToList(list, sizeof(list), i, s_BasketCount, what);
            }
            std::snprintf(msg, sizeof(msg), Tr("Aan %s: %s", "To %s: %s"), coop::net_probe::Name(s_BasketTo).c, list);
            SayInMenu(msg);
        }

        void BasketTick(bool canTouch) {
            auto tail = s_Picks.m_Tail.load(std::memory_order_relaxed);
            const auto head = s_Picks.m_Head.load(std::memory_order_acquire);
            for (; tail != head; ++tail) {
                const MenuPick pick = s_Picks.m_Items[tail % PickQueue::Size];
                s_Picks.m_Tail.store(tail + 1, std::memory_order_release);
                BasketAdd(pick);
            }
            if (s_BasketCount == 0)
                return;
            if (!coop::net_probe::Online(s_BasketTo))
                s_BasketCount = 0;
            else if (canTouch)
                BasketSend();
        }

        /* De banners van aanbiedingen die nog wachten, gaan weg (beantwoord, verlopen, gever weg) ; een ander open aanbod
           wordt daarna opnieuw getoond. */
        void QuickOfferBannersDone() {
            coop::notify::Cancel(coop::notify::TagGiveOffer);
            for (Quick& o : s_Quick)
                if (o.m_Step == QStep::Offered)
                    o.m_Shown = false;
        }

        /* Is er plek voor alles wat m_Fits heeft ? Het spel telt zelf (vakken voor wapens, stapels tot 999). */
        bool HasRoom(const Quick& first) {
            const auto asked = [&](const Quick& q) { return SameQuestion(q, first) && q.m_Fits; };
            for (const Quick& q : s_Quick) {
                if (!asked(q))
                    continue;
                int kind = 0;  /* wapens, kleding en gerechten : elk stuk een eigen vak, dus samen tellen */
                int pile = 0;  /* dezelfde stapel in meer aanbiedingen */
                for (const Quick& o : s_Quick) {
                    if (!asked(o))
                        continue;
                    kind += o.m_Type == q.m_Type || (IsArmor(o.m_Type) && IsArmor(q.m_Type));
                    pile += std::strcmp(o.m_Item.m_Name, q.m_Item.m_Name) == 0 ? o.m_Item.m_Count : 0;
                }
                if (coop::game::IsCooked(q.m_Type, q.m_Item.m_Name)) {
                    const int n = coop::game::ReadPouch(s_Pouch, PouchLimit, 1u << FoodType);
                    int food = 0;
                    for (int i = 0; i < n; i++)
                        food += s_Pouch[i].m_InInventory;
                    if (n < 0 || food + kind > 60)
                        return false;
                } else if (coop::game::CannotGetItem(q.m_Item.m_Name, Stackable(q.m_Type) ? pile : kind)) {
                    return false;
                }
            }
            return true;
        }

        /* Antwoord op alles wat deze speler aanbiedt. Wat niet past, blijft open staan en houdt de rest niet tegen. */
        void QuickAnswer(const Quick& first, bool yes) {
            /* Geen plek : niet aannemen (het voorwerp zou bij ons blijven wachten en verloren gaan als het spel sluit). Het
               aanbod blijft open : plek maken en opnieuw ja, of nee zeggen. */
            const Quick lead = first;
            int fits = 0, left = 0;
            for (Quick& q : s_Quick)
                q.m_Fits = false;
            for (Quick& q : s_Quick) {
                if (!SameQuestion(q, lead))
                    continue;
                q.m_Fits = true;
                if (yes && !HasRoom(lead)) {
                    q.m_Fits = false;
                    q.m_Yes = false;  /* ja uit het menu : niet elk beeld opnieuw proberen, de vraag komt terug */
                }
                (q.m_Fits ? fits : left)++;
            }
            if (fits == 0) {
                Say(Tr("Geen plek in je tas · maak eerst ruimte", "No room in your bag · make space first"));
                Logging.Log("[botw-coop] geven : aanbod %u niet aangenomen, geen plek", lead.m_Serial);
                return;
            }
            /* In het menu gaat ons ja pas weg als het menu dicht is : dan kunnen we het voorwerp meteen toevoegen. Stopt de
               speler in het menu met spelen, dan heeft de gever het nog. */
            const bool wait = yes && MenuOpen();
            for (Quick& q : s_Quick) {
                if (!SameQuestion(q, lead) || !q.m_Fits)
                    continue;
                q.m_Fits = false;  /* een keer : SameQuestion verandert door het antwoord hieronder */
                q.m_Yes = wait;
                if (wait)
                    continue;
                QuickSend("GIVR %d %u %d\n", q.m_Peer, q.m_Serial, yes ? 1 : 0);
                QuickStillWaiting(false, q.m_Peer);
                Logging.Log("[botw-coop] geven : aanbod %u van J%d %s", q.m_Serial, q.m_Peer, yes ? "aangenomen" : "geweigerd");
                if (yes) {
                    q.m_Step = QStep::Accepting;
                    q.m_SinceMs = coop::clock::NowMs();
                } else {
                    q = Quick {};
                }
            }
            QuickOfferBannersDone();
            char msg[96];
            if (wait) {
                Logging.Log("[botw-coop] geven : ja op aanbod %u, verzonden zodra het menu dicht is", lead.m_Serial);
                SayInMenu(Tr("Aangenomen · je krijgt het als je het menu sluit", "Accepted · you get it when you close the menu"));
            } else if (yes && left > 0) {
                Say(Tr("Niet alles past · maak ruimte voor de rest", "Not everything fits · make room for the rest"));
            } else if (yes) {
                Say(Tr("Aangenomen · even wachten", "Accepted · one moment"));
            } else {
                std::snprintf(msg, sizeof(msg), Tr("Geweigerd · terug naar %s", "Declined · back to %s"), lead.m_From);
                Say(msg);
            }
        }

        /* Oudste open vraag, als alle delen van de bundel er zijn (of na 0,7 s). */
        Quick* OpenOffer() {
            Quick* first = QuickFirstOffer();
            if (first == nullptr)
                return nullptr;
            int parts = 0;
            /* De nieuwste bundel telt : daarvan kunnen nog delen onderweg zijn. */
            const Quick* last = first;
            for (const Quick& q : s_Quick)
                if (SameQuestion(q, *first) && q.m_SinceMs > last->m_SinceMs)
                    last = &q;
            for (const Quick& q : s_Quick)
                parts += q.m_Step == QStep::Offered && SameBundle(q, *last);
            return parts >= BundleSize(*last) || coop::clock::NowMs() - last->m_SinceMs > 700 ? first : nullptr;
        }

        void OfferText(const Quick& first, char* out, std::size_t cap) {
            char list[192] = {}, what[128];
            /* Dezelfde stapel uit meer aanbiedingen telt als een regel : "10 x Krekel". */
            const auto leads = [&](const Quick& q) {
                if (!SameQuestion(q, first))
                    return false;
                for (const Quick* o = s_Quick; o != &q; o++)
                    if (Stackable(q.m_Type) && !coop::game::IsCooked(q.m_Type, q.m_Item.m_Name) && SameQuestion(*o, first)
                            && std::strcmp(o->m_Item.m_Name, q.m_Item.m_Name) == 0)
                        return false;
                return true;
            };
            int total = 0, index = 0;
            for (const Quick& q : s_Quick)
                total += leads(q);
            for (const Quick& q : s_Quick)
                if (leads(q)) {
                    static Quick shown;
                    shown = q;
                    if (Stackable(q.m_Type) && !coop::game::IsCooked(q.m_Type, q.m_Item.m_Name)) {
                        shown.m_Item.m_Count = 0;
                        for (const Quick& o : s_Quick)
                            if (SameQuestion(o, first) && std::strcmp(o.m_Item.m_Name, q.m_Item.m_Name) == 0)
                                shown.m_Item.m_Count += o.m_Item.m_Count;
                    }
                    QuickDescribe(shown, what, sizeof(what), true);
                    AddToList(list, sizeof(list), index++, total, what);
                }
            std::snprintf(out, cap, Tr("%s geeft je %s", "%s gives you %s"), first.m_From, list);
        }

        /* Gekookt gerecht : GIVK komt vlak voor zijn GIVE. */
        struct CookNote {
            int m_From = 0;
            unsigned m_Serial = 0;
            coop::game::CookData m_Cook;
            char m_Ingredients[coop::game::CookIngredients][48] = {};
        };
        CookNote s_CookNotes[coop::players::Max];   /* een per gever */

        bool ValidCook(const coop::game::CookData& c) {
            return c.m_Hearts >= 0 && c.m_Hearts <= 1000 && c.m_Seconds >= 0 && c.m_Seconds <= 100000 && c.m_Price >= 0
                   && c.m_Price <= 100000 && c.m_Effect >= -1 && c.m_Effect <= 100 && c.m_Level >= 0 && c.m_Level <= 10000;
        }

        /* "<kwarten> <duur> <prijs> <effect> <sterkte> [ingredienten]" */
        bool ReadCook(const char* text, coop::game::CookData& c, char (&in)[coop::game::CookIngredients][48]) {
            int hearts = 0, seconds = 0, price = 0, effect = 0, level = 0;
            if (std::sscanf(text, "%d %d %d %d %d %47s %47s %47s %47s %47s", &hearts, &seconds, &price, &effect, &level,
                            in[0], in[1], in[2], in[3], in[4]) < 5)
                return false;
            c = { hearts, seconds, price, effect, level };
            for (const auto& name : in)
                if (name[0] != '\0' && !ValidName(name))
                    return false;
            return ValidCook(c);
        }

        void HandleCookNote(const char* line) {
            CookNote note;
            int end = 0;
            if (std::sscanf(line, "GIVK %d %u%n", &note.m_From, &note.m_Serial, &end) == 2
                    && ReadCook(line + end, note.m_Cook, note.m_Ingredients)) {
                static int s_Next = 0;
                CookNote* slot = nullptr;
                for (CookNote& n : s_CookNotes)
                    if (n.m_From == note.m_From)
                        slot = &n;
                if (slot == nullptr)
                    slot = &s_CookNotes[s_Next++ % coop::players::Max];
                *slot = note;
            }
        }

        /* Kan dit gegeven worden ? (het gerecht zelf : ReadCook) */
        bool ValidGift(int type, const char* name, int count, int durability, unsigned modFlags, int modValue) {
            if (type < 0 || type > 31 || (GiveTypes & (1u << type)) == 0 || !ValidName(name) || IsBound(name) || count < 1
                    || count > MaxQuickBatch || (coop::game::IsCooked(type, name) && count != 1))
                return false;
            if (IsArmor(type))
                return count == 1 && std::strncmp(name, "Armor_", 6) == 0 && durability >= 0 && durability <= 15 && modFlags == 0
                       && modValue == 0;
            return Stackable(type) ? durability == 0 && modFlags == 0 && modValue == 0 : count == 1 && durability > 0;
        }

        /* GIVE, GIVR, GIVD van de relay (met het id van de afzender ervoor). Waar als de regel van ons is. */
        bool QuickHandle(const char* line) {
            int from = 0, type = 0, count = 0, durability = 0, modValue = 0, other = 0, answer = 0, end = 0;
            unsigned serial = 0, modFlags = 0;
            char name[48] = {};
            const int local = coop::session::g_LocalId;
            if (std::strncmp(line, "GIVK ", 5) == 0) {
                HandleCookNote(line);
                return true;
            }
            if (std::strncmp(line, "GIVE ", 5) == 0) {
                if (std::sscanf(line, "GIVE %d %u %d %47s %d %d %x %d%n", &from, &serial, &type, name, &count, &durability,
                                &modFlags, &modValue, &end) != 8 || line[end] != '\0')
                    return true;
                const bool cooked = coop::game::IsCooked(type, name);
                const CookNote* note = nullptr;
                for (const CookNote& n : s_CookNotes)
                    if (cooked && n.m_From == from && n.m_Serial == serial)
                        note = &n;
                if (from <= 0 || from == local || serial == 0 || !ValidGift(type, name, count, durability, modFlags, modValue)
                        || (cooked && note == nullptr))
                    return true;
                if (QuickFind(false, from, serial) != nullptr)
                    return true;
                Quick* q = QuickFree();
                if (q == nullptr) {
                    QuickSend("GIVR %d %u 0\n", from, serial);
                    Logging.Log("[botw-coop] geven : aanbod %u van J%d geweigerd, geen plek (te veel aanbiedingen)", serial, from);
                    return true;
                }
                *q = Quick {};
                std::snprintf(q->m_Item.m_Name, sizeof(q->m_Item.m_Name), "%s", name);
                std::snprintf(q->m_Item.m_Id, sizeof(q->m_Item.m_Id), "krijg%u", serial);
                q->m_Item.m_Count = count;
                q->m_Item.m_Value = durability;
                q->m_Item.m_ModFlags = modFlags;
                q->m_Item.m_ModValue = modValue;
                q->m_Item.m_Type = type;
                if (cooked) {
                    q->m_Item.m_Cook = note->m_Cook;
                    std::memcpy(q->m_Item.m_Ingredients, note->m_Ingredients, sizeof(q->m_Item.m_Ingredients));
                }
                q->m_Type = type;
                q->m_Peer = from;
                q->m_Serial = serial;
                q->m_SinceMs = coop::clock::NowMs();
                q->m_Step = QStep::Offered;
                std::snprintf(q->m_From, sizeof(q->m_From), "%s", coop::net_probe::Name(from).c);
                Logging.Log("[botw-coop] geven : J%d biedt %s x%d aan (aanbod %u)", from, name, count, serial);
                QuickOfferBannersDone();  /* de vraag komt opnieuw, met dit erbij */
                return true;
            }
            if (std::strncmp(line, "GIVR ", 5) == 0) {
                /* GIVR <ontvanger> <gever> <nr> <0|1> */
                if (std::sscanf(line, "GIVR %d %d %u %d%n", &from, &other, &serial, &answer, &end) != 4 || line[end] != '\0'
                        || other != local || from <= 0)
                    return true;
                Quick* q = QuickFind(true, from, serial);
                /* Het ja is al verwerkt : een dubbel antwoord mag het besluit niet intrekken. */
                if (q != nullptr && q->m_Peer == from && (q->m_Step == QStep::Agreed || q->m_Step == QStep::Commit
                                                              || q->m_Step == QStep::Decided || q->m_Step == QStep::Take))
                    return true;
                if (q == nullptr || q->m_Step != QStep::Sent || q->m_Peer != from) {
                    if (answer == 1)
                        QuickSend("GIVD %u %d 0\n", serial, from);  /* te laat : het aanbod is al vervallen */
                    Logging.Log("[botw-coop] geven : late reactie van J%d op aanbod %u genegeerd", from, serial);
                    return true;
                }
                QuickStillWaiting(true, from);
                if (answer == 1) {
                    Logging.Log("[botw-coop] geven : aanbod %u aangenomen door J%d, voorwerp wordt afgeschreven", serial, from);
                    q->m_Step = QStep::Agreed;
                    q->m_SinceMs = coop::clock::NowMs();
                } else {
                    Logging.Log("[botw-coop] geven : aanbod %u geweigerd door J%d, voorwerp blijft bij ons", serial, from);
                    QuickKept(*q, Tr("Geweigerd, je houdt: %s", "Declined, you keep: %s"));
                }
                return true;
            }
            if (std::strncmp(line, "GIVF ", 5) == 0) {
                /* GIVF <nr> : de relay kon onze gift niet vastleggen. Er is nog niets weggehaald. */
                if (std::sscanf(line, "GIVF %u%n", &serial, &end) != 1 || line[end] != '\0')
                    return true;
                if (Quick* q = QuickFind(true, 0, serial); q != nullptr && q->m_Step == QStep::Decided) {
                    Logging.Log("[botw-coop] geven : aanbod %u gaat niet door (server), voorwerp blijft bij ons", serial);
                    QuickKept(*q, Tr("Niet gegeven: %s", "Not given: %s"));
                }
                return true;
            }
            if (std::strncmp(line, "GIVD ", 5) == 0) {
                /* GIVD <gever> <nr> <ontvanger of 0> <0|1> */
                if (std::sscanf(line, "GIVD %d %u %d %d%n", &from, &serial, &other, &answer, &end) != 4 || line[end] != '\0')
                    return true;
                Quick* q = QuickFind(false, from, serial);
                if (q == nullptr || q->m_Step == QStep::Credit)
                    return true;
                if (other == local && answer == 1 && q->m_Step == QStep::Accepting) {
                    q->m_Step = QStep::Credit;
                    q->m_Item.m_RetryAt = 0;
                    Logging.Log("[botw-coop] geven : aanbod %u van J%d is voor ons, wordt toegevoegd", serial, from);
                    return true;
                }
                Logging.Log("[botw-coop] geven : aanbod %u van J%d vervallen", serial, from);
                char msg[96];
                std::snprintf(msg, sizeof(msg), Tr("Aanbod van %s verlopen", "Offer from %s expired"), q->m_From);
                const bool offered = q->m_Step == QStep::Offered;
                *q = Quick {};
                if (offered)
                    QuickOfferBannersDone();
                Say(msg);
                return true;
            }
            return false;
        }

        /* Alles wat na een ja binnenkomt, wordt een bericht : "Ontvangen: 7 x Appel en nog 3". */
        char s_GotFirst[128] = {};
        Entry s_GotItem;
        int s_GotKinds = 0;
        std::uint64_t s_GotSince = 0;

        void QuickGot(const Quick& q) {
            const bool same = s_GotKinds == 1 && Stackable(q.m_Type) && !coop::game::IsCooked(q.m_Type, q.m_Item.m_Name)
                              && std::strcmp(s_GotItem.m_Name, q.m_Item.m_Name) == 0;
            if (s_GotKinds == 0)
                s_GotSince = coop::clock::NowMs();
            if (s_GotKinds == 0 || same) {
                static Quick shown;
                shown = q;
                if (same)
                    shown.m_Item.m_Count += s_GotItem.m_Count;
                s_GotItem = shown.m_Item;
                QuickDescribe(shown, s_GotFirst, sizeof(s_GotFirst));
                s_GotKinds = 1;
            } else {
                s_GotKinds++;
            }
        }

        void QuickGotTick() {
            if (s_GotKinds == 0)
                return;
            const auto now = coop::clock::NowMs();
            bool more = false;
            for (const Quick& q : s_Quick)
                more |= q.m_Step == QStep::Credit || q.m_Step == QStep::Accepting;
            if (now - s_GotSince < 300 || (more && now - s_GotSince < 3000))
                return;
            char list[160] = {}, msg[224];
            std::snprintf(list, sizeof(list), "%s", s_GotFirst);
            if (s_GotKinds > 1) {
                const std::size_t n = std::strlen(list);
                std::snprintf(list + n, sizeof(list) - n, Tr(" en nog %d", " and %d more"), s_GotKinds - 1);
            }
            std::snprintf(msg, sizeof(msg), Tr("Ontvangen: %s", "Received: %s"), list);
            Say(msg);
            s_GotKinds = 0;
        }

        /* Fil du jeu, chaque image : banners, termijnen, teruggeven en toevoegen (alleen als canTouch). */
        void QuickTick(bool canTouch) {
            const auto now = coop::clock::NowMs();
            /* Toevoegen alleen zonder open menu : dat wijst naar de voorwerpen en vakken van daarvoor. */
            const bool canAdd = canTouch && !MenuOpen();
            const int partner = PartnerId();
            /* Save gelezen, maar de oude wereld staat er nog : wat nu in de tas komt, gaat bij het laden verloren. */
            static std::uint32_t s_Loads = 0;
            static std::uint64_t s_LoadMs = 0;
            static bool oldWorld = false;
            if (const auto loads = coop::saves::ReadEvents().m_Loaded; loads != s_Loads) {
                s_Loads = loads;
                s_LoadMs = now;
                oldWorld = true;
            }
            if (!coop::game::IsWorldReady() || now - s_LoadMs > 60000)
                oldWorld = false;
            /* Eerst de besluiten die echt verzonden of juist weggegooid zijn (voor de reset hieronder). */
            for (int pass = 0; pass < 2; pass++) {
                std::uint32_t serial = 0;
                while ((pass == 0 ? s_CommitSent : s_CommitDropped).Pop(serial)) {
                    for (Quick& q : s_Quick) {
                        if (q.m_Step != QStep::Commit || q.m_Serial != serial)
                            continue;
                        char what[128], msg[192];
                        if (pass == 0) {
                            Logging.Log("[botw-coop] geven : besluit %u verzonden, %s x%d is van J%d", serial, q.m_Item.m_Name,
                                        q.m_Item.m_Count, q.m_Peer);
                            if (BundleDescribe(q, what, sizeof(what))) {
                                const char* format = Tr("%s nam %s aan", "%s accepted %s");
                                FitBanner(what, format, q.m_From);
                                std::snprintf(msg, sizeof(msg), format, q.m_From, what);
                                Say(msg);
                            }
                            q = Quick {};
                            coop::gesture::Request(coop::gesture::Kind::HandOver);
                        } else {
                            Logging.Log("[botw-coop] geven : besluit %u niet verzonden (verbinding weg), voorwerp gaat terug", serial);
                            q.m_Step = QStep::Return;
                            q.m_Item.m_RetryAt = 0;
                        }
                    }
                }
            }
            const bool reset = s_QuickReset.exchange(false, std::memory_order_acquire);
            for (Quick& q : s_Quick) {
                char what[128], msg[192];
                switch (q.m_Step) {
                    case QStep::Free:
                        break;
                    case QStep::Sent:
                    case QStep::Agreed: {
                        const char* kept = Tr("Niet gegeven: %s", "Not given: %s");
                        const bool agreed = q.m_Step == QStep::Agreed;
                        if (reset || !coop::net_probe::Online(q.m_Peer)) {
                            Logging.Log("[botw-coop] geven : partner weg, aanbod %u vervalt", q.m_Serial);
                            QuickKept(q, kept);
                        } else if (q.m_Item.m_LoadEpoch != coop::saves::ReadEvents().m_Loaded) {
                            /* Een save wordt geladen : nu afschrijven zou in de oude wereld zijn en het voorwerp verdubbelen. */
                            Logging.Log("[botw-coop] geven : aanbod %u vervalt, save geladen", q.m_Serial);
                            QuickSend("@%d GIVD %u 0 0\n", q.m_Peer, q.m_Serial);
                            QuickKept(q, kept);
                        } else if (agreed ? now - q.m_SinceMs >= QuickDebitMs : QuickExpired(q, now)) {
                            Logging.Log("[botw-coop] geven : aanbod %u verlopen, voorwerp blijft bij ons", q.m_Serial);
                            QuickSend("@%d GIVD %u 0 0\n", q.m_Peer, q.m_Serial);
                            QuickKept(q, kept);
                        } else if (agreed && canTouch && coop::mail::g_Cap.load(std::memory_order_acquire)) {
                            if (const int have = Takeable(q.m_Item); have >= 0 && have < q.m_Item.m_Count) {
                                Logging.Log("[botw-coop] geven : aanbod %u vervalt, %s x%d niet meer aanwezig", q.m_Serial,
                                            q.m_Item.m_Name, q.m_Item.m_Count);
                                QuickSend("@%d GIVD %u 0 0\n", q.m_Peer, q.m_Serial);
                                QuickKept(q, Tr("Geven mislukt: %s", "Giving failed: %s"));
                            } else if (have >= 0) {
                                q.m_Step = QStep::Decided;
                                q.m_SinceMs = now;
                                q.m_Item.m_RetryAt = 0;
                                Logging.Log("[botw-coop] geven : aanbod %u, de server legt de gift vast", q.m_Serial);
                            }
                        } else if (agreed && canTouch) {
                            bool held = false;
                            if (!QuickDebit(q.m_Item, held)) {
                                if (held) {
                                    /* Link heeft dit voorwerp nu in zijn handen : wachten tot het terug is, of tot de termijn om is. */
                                    if (!q.m_HeldShown)
                                        SayInMenu(Tr("Leg eerst terug wat je vasthoudt", "First put back what you are holding"));
                                    q.m_HeldShown = true;
                                    break;
                                }
                                Logging.Log("[botw-coop] geven : aanbod %u vervalt, %s x%d niet meer aanwezig", q.m_Serial,
                                            q.m_Item.m_Name, q.m_Item.m_Count);
                                QuickSend("@%d GIVD %u 0 0\n", q.m_Peer, q.m_Serial);
                                QuickKept(q, Tr("Geven mislukt: %s", "Giving failed: %s"));
                                break;
                            }
                            q.m_SaveEpoch = coop::saves::ReadEvents().m_Committed;
                            q.m_Item.m_RetryAt = 0;
                            q.m_SinceMs = now;
                            char decision[48];
                            std::snprintf(decision, sizeof(decision), "GIVD %u %d 1\n", q.m_Serial, q.m_Peer);
                            const bool queued = s_QuickOut.Push(decision);
                            /* Niet in de wachtrij : de ontvanger krijgt niets, de gever krijgt het terug. */
                            q.m_Step = queued ? QStep::Commit : QStep::Return;
                            Logging.Log("[botw-coop] geven : aanbod %u afgeschreven, %s", q.m_Serial,
                                        queued ? "besluit wordt verzonden" : "wachtrij vol, voorwerp gaat terug");
                        }
                        break;
                    }
                    case QStep::Commit:
                        /* Wacht op PopQuickOutgoing of OnDisconnect (hierboven). Niet terug op tijd : de regel kan nog
                           verzonden worden en dan zou het voorwerp dubbel zijn. */
                        if (now - q.m_SinceMs > 30000 && q.m_Item.m_RetryAt == 0) {
                            q.m_Item.m_RetryAt = 1;
                            Logging.Log("[botw-coop] geven : besluit %u na 30 s nog niet verzonden", q.m_Serial);
                        }
                        break;
                    case QStep::Return:
                        if (const auto saves = coop::saves::ReadEvents(); q.m_Item.m_LoadEpoch != saves.m_Loaded
                            && saves.m_Committed != q.m_SaveEpoch && saves.m_LoadedSlot == saves.m_CommittedSlot) {
                            /* Die save is van na het afschrijven : het voorwerp moet nog steeds terug. */
                            q.m_Item.m_LoadEpoch = saves.m_Loaded;
                        } else if (q.m_Item.m_LoadEpoch != saves.m_Loaded) {
                            /* Net na het afschrijven een save geladen : daarin is het voorwerp nog niet afgeschreven. */
                            Logging.Log("[botw-coop] geven : aanbod %u, save geladen na het afschrijven, niet teruggegeven", q.m_Serial);
                            q = Quick {};
                            break;
                        }
                        if (!canAdd || oldWorld || !AddItems(q.m_Item))
                            break;
                        Logging.Log("[botw-coop] geven : %s x%d teruggegeven (aanbod %u)", q.m_Item.m_Name, q.m_Item.m_Count, q.m_Serial);
                        QuickDescribe(q, what, sizeof(what));
                        std::snprintf(msg, sizeof(msg), Tr("Niet verstuurd, terug: %s", "Not sent, returned: %s"), what);
                        coop::notify::Post(msg);
                        q = Quick {};
                        break;
                    case QStep::Decided: {
                        /* Het voorwerp is nog bij ons. Herhalen mag : de relay legt een gift een keer vast. */
                        const bool cap = coop::mail::g_Cap.load(std::memory_order_acquire);
                        if (cap || partner == 0)
                            q.m_SinceMs = now;
                        if (cap && now >= q.m_Item.m_RetryAt) {
                            q.m_Item.m_RetryAt = now + 5000;
                            QuickSend("GIVO %u\n", q.m_Serial);
                        } else if (now - q.m_SinceMs > 60000) {
                            Logging.Log("[botw-coop] geven : aanbod %u vervalt, deze server legt niets vast", q.m_Serial);
                            QuickKept(q, Tr("Niet gegeven: %s", "Not given: %s"));
                        }
                        break;
                    }
                    case QStep::Take: {
                        if (!canTouch || oldWorld || now < q.m_Item.m_RetryAt)
                            break;
                        q.m_Item.m_RetryAt = now + 1000;
                        const int have = Takeable(q.m_Item);
                        if (have < 0)
                            break;
                        if (have < q.m_Item.m_Count)
                            Logging.Log("[botw-coop] geven : opdracht %u, nog %d van %d x %s aanwezig", q.m_Serial, have,
                                        q.m_Item.m_Count, q.m_Item.m_Name);
                        q.m_Item.m_Count = have < q.m_Item.m_Count ? have : q.m_Item.m_Count;
                        bool held = false;
                        if (have > 0 && !QuickDebit(q.m_Item, held)) {
                            /* In zijn handen of uitgerust : het is al van de ander, dus wachten tot het weg kan. */
                            if (!q.m_HeldShown) {
                                QuickDescribe(q, what, sizeof(what));
                                std::snprintf(msg, sizeof(msg), MenuOpen() ? Tr("Sluit het menu om te geven: %s", "Close the menu to give: %s")
                                                                           : Tr("Leg eerst weg: %s", "Put this away first: %s"), what);
                                Say(msg);
                                Logging.Log("[botw-coop] geven : opdracht %u wacht, %s is in gebruik", q.m_Serial, q.m_Item.m_Name);
                            }
                            q.m_HeldShown = true;
                            break;
                        }
                        if (have > 0) {
                            Logging.Log("[botw-coop] geven : opdracht %u, %s x%d weggehaald", q.m_Serial, q.m_Item.m_Name, q.m_Item.m_Count);
                            coop::gesture::Request(coop::gesture::Kind::HandOver);
                            if (BundleDescribe(q, what, sizeof(what))) {
                                const char* format = Tr("%s nam %s aan", "%s accepted %s");
                                FitBanner(what, format, q.m_From);
                                std::snprintf(msg, sizeof(msg), format, q.m_From, what);
                                Say(msg);
                            }
                        }
                        coop::mail::Done(q.m_Mail);
                        q = Quick {};
                        break;
                    }
                    case QStep::Offered:
                    case QStep::Accepting:
                        if (reset || !coop::net_probe::Online(q.m_Peer)) {
                            Logging.Log("[botw-coop] geven : gever J%d weg, aanbod %u vervalt", q.m_Peer, q.m_Serial);
                            std::snprintf(msg, sizeof(msg), Tr("%s is weg · aanbod vervallen", "%s left · offer cancelled"), q.m_From);
                            const bool offered = q.m_Step == QStep::Offered;
                            q = Quick {};
                            if (offered)
                                QuickOfferBannersDone();
                            coop::notify::Post(msg);
                        } else if (q.m_Step == QStep::Accepting ? now - q.m_SinceMs >= QuickAcceptMs : QuickExpired(q, now)) {
                            /* De gever houdt het dan (kortere termijn) ; zonder GIVD 1 nooit toevoegen. */
                            Logging.Log("[botw-coop] geven : aanbod %u van J%d verlopen", q.m_Serial, q.m_Peer);
                            std::snprintf(msg, sizeof(msg), Tr("Aanbod van %s verlopen", "Offer from %s expired"), q.m_From);
                            const bool offered = q.m_Step == QStep::Offered;
                            q = Quick {};
                            if (offered)
                                QuickOfferBannersDone();
                            coop::notify::Post(msg);
                        } else if (q.m_Step == QStep::Offered && q.m_Yes && canAdd) {
                            QuickAnswer(q, true);
                        } else if (canAdd && &q == OpenOffer() && !coop::tpa::HasIncoming()
                                   && (!q.m_Shown || now - q.m_ShownAt >= OfferRepeatMs)) {
                            q.m_Shown = true;
                            q.m_ShownAt = now;
                            char offer[288];
                            OfferText(q, offer, sizeof(offer));
                            coop::notify::Post(offer, coop::notify::TagGiveOffer);
                            char keys[96];
                            coop::notify::Post(coop::mouse_input::KeyText(keys, sizeof(keys), coop::notify::BannerChars, coop::mouse::Ask::YesNo) ? keys
                                                   : Tr("Houd ingedrukt: links = ja, rechts = nee", "Hold a stick in: left = yes, right = no"),
                                               coop::notify::TagGiveOffer);
                        }
                        break;
                    case QStep::Credit:
                        if (!canAdd || oldWorld || !AddItems(q.m_Item))
                            break;
                        Logging.Log("[botw-coop] geven : %s x%d ontvangen van J%d (aanbod %u)", q.m_Item.m_Name, q.m_Item.m_Count, q.m_Peer, q.m_Serial);
                        QuickGot(q);
                        coop::gesture::Request(coop::gesture::Kind::HandOver);
                        coop::mail::Done(q.m_Mail);
                        q = Quick {};
                        break;
                }
            }
        }

        /* ---- Sticks als antwoord, en de regel onderaan in het menu ---- */
        std::atomic<bool> s_Answerable { false };   /* speldraad -> padlezing : een stick vasthouden is nu het antwoord */
        std::atomic<int> s_Answer { 0 };            /* padlezing -> speldraad : 1 ja, 2 nee */

        struct MenuLine {
            char m_Text[128];
        };
        coop::SeqValue<MenuLine> s_MenuLine;

        void AnswerTick(bool canTouch) {
            const auto now = coop::clock::NowMs();
            const bool menu = MenuOpen();
            Quick* offer = OpenOffer();
            /* Pas als de vraag een hele houdtijd in beeld is : anders was dit vasthouden voor iets anders begonnen. */
            static std::uint32_t s_Serial = 0;
            static std::uint64_t s_Since = 0;
            const bool visible = offer != nullptr && canTouch && (menu || offer->m_Shown) && !coop::tpa::HasIncoming();
            if (!visible || offer->m_Serial != s_Serial) {
                s_Serial = visible ? offer->m_Serial : 0;
                s_Since = now;
            }
            s_Answerable.store(visible && now - s_Since >= coop::HoldButton::HoldMs, std::memory_order_relaxed);
            if (const int answer = s_Answer.exchange(0, std::memory_order_acquire); answer != 0 && visible)
                QuickAnswer(*offer, answer == 1);

            char text[288] = {};
            if (menu) {
                offer = OpenOffer();
                if (now < s_MenuSayUntil) {
                    std::snprintf(text, sizeof(text), "%s", s_MenuSay);
                } else if (offer != nullptr && !coop::tpa::HasIncoming()) {
                    if (now / 2500 % 2 == 0)
                        OfferText(*offer, text, sizeof(text));
                    else if (!coop::mouse_input::KeyText(text, sizeof(text), 60, coop::mouse::Ask::YesNo))
                        std::snprintf(text, sizeof(text), "%s", Tr("Houd linker stick: ja · Houd rechter stick: nee", "Hold left stick: yes · Hold right stick: no"));
                }
            }
            MenuLine line {};
            coop::ClipText(line.m_Text, sizeof(line.m_Text), text, 60);   /* het tekstvak houdt 64 tekens */
            static MenuLine s_Last {};
            if (std::memcmp(&line, &s_Last, sizeof(line)) != 0) {
                s_Last = line;
                s_MenuLine.Store(line);
            }
        }

        /* Une ligne du relais, sur le fil du jeu. */
        void Handle(const char* line) {
            if (QuickHandle(line))
                return;
            char id[40] = {}, word[48] = {}, name[48] = {}, giver[40] = {};
            int giverPid = 0, count = 0, durability = 0, value = 0;
            unsigned modifier = 0;
            const char* profile = coop::saves::ProfileId();
            if (std::sscanf(line, "TXV %39s %d %47s %d %d %x %d %39s", id, &giverPid, name, &count, &durability, &modifier, &value, giver) == 8) {
                /* Materiau : 1 a 99 exemplaires sans durabilite ; equipement : un exemplaire avec durabilite et bonus. */
                const bool equipment = durability > 0;
                if (!ValidId(id) || !ValidId(giver) || !ValidName(name) || count < 1 || count > MaxBatch || durability < 0
                        || (equipment && count != 1) || (!equipment && (modifier != 0 || value != 0)))
                    return;
                if (coop::saves::HasMarker('C', id))
                    return;
                Entry* e = Allocate(id);
                if (e == nullptr)
                    return;
                if (e->m_Role == Role::Receiver && e->m_Step != Step::Done)
                    return;
                std::snprintf(e->m_Name, sizeof(e->m_Name), "%s", name);
                e->m_Count = count;
                e->m_Value = durability;
                e->m_ModFlags = modifier;
                e->m_ModValue = value;
                e->m_Role = Role::Receiver;
                e->m_Step = Step::Offered;
                e->m_OwnDeposit = profile != nullptr && std::strcmp(giver, profile) == 0;
                e->m_SinceMs = coop::clock::NowMs();
                Logging.Log("[botw-coop] transfers : %s in bewaring (speler %d), aanbod %.8s", name, giverPid, id);
            } else if (std::sscanf(line, "TXA %39s %47s", id, word) == 2) {
                Entry* e = Find(id);
                if (e == nullptr)
                    return;
                if (e->m_Role == Role::Receiver && e->m_Step == Step::Claiming
                        && std::strcmp(word, "ASSIGNED") == 0) {
                    if (e->m_LoadEpoch != coop::saves::ReadEvents().m_Loaded) {
                        *e = Entry {};
                        return;
                    }
                    e->m_Step = Step::Credit;
                    e->m_RetryAt = 0;
                } else if (e->m_Role == Role::Receiver && e->m_Step == Step::Claiming
                        && std::strcmp(word, "DELIVERED") == 0) {
                    e->m_Step = Step::Done;
                }
            } else if (std::sscanf(line, "TXF %39s %47s", id, word) == 2) {
                Entry* e = Find(id);
                if (e == nullptr)
                    return;
                Logging.Log("[botw-coop] transfers : weigering %.8s (%s)", id, word);
                if (e->m_Role == Role::Receiver && e->m_Step == Step::Claiming) {
                    e->m_Step = std::strcmp(word, "point_indetermine") == 0 ? Step::Offered : Step::Done;
                    coop::notify::Post(Tr("Ruilen niet mogelijk · check je save", "Trading not possible · check your save"));
                }
            } else if (std::sscanf(line, "TXR %39s %47s", id, word) == 2) {
                Logging.Log("[botw-coop] transfers : afstemming %.8s -> %s", id, word);
                if (std::strcmp(word, "remis_en_depot") == 0)
                    if (Entry* e = Find(id); e != nullptr && e->m_Role == Role::Receiver)
                        *e = Entry {};  /* crédit en attente annulé avant la nouvelle offre */
                if (std::strcmp(word, "divergence") == 0) {
                    if (Entry* e = Find(id))
                        *e = Entry {};
                    coop::notify::Post(Tr("Ruil klopt niet meer: handmatig oplossen", "Trade mismatch: resolve manually"));
                }
            } else if (std::sscanf(line, "TXP %39s %47s %47s", id, word, name) == 3) {
                /* Attribution en cours a notre nom sans credit dans l'etat du jeu : on reclame de nouveau (idempotent). */
                if (std::strcmp(word, "ASSIGNED") == 0 && name[0] == 'R' && !coop::saves::HasMarker('C', id)) {
                    Entry* e = Find(id);
                    if (e != nullptr && e->m_Name[0] != '\0') {
                        e->m_Role = Role::Receiver;
                        Claim(*e);
                    }
                }
            } else if (std::sscanf(line, "TXT %39s %d", id, &giverPid) == 2) {
                if (Entry* e = Find(id); e != nullptr && giverPid != coop::session::g_LocalId)
                    e->m_Step = Step::Done;
            } else if (std::sscanf(line, "TXN %39s %d", id, &giverPid) == 2) {
                if (Entry* e = Find(id); e != nullptr && e->m_OwnDeposit && e->m_Step == Step::Offered) {
                    char msg[288];
                    char what[128];
                    DescribeItem(what, sizeof(what), Label(*e), e->m_Count, e->m_Value, e->m_ModFlags, e->m_ModValue, coop::config::g_English);
                    char format[160];
                    FitKeys(what, format, Tr("%s geweigerd · {L}+{R}+{X} terugnemen", "%s declined · {L}+{R}+{X} to take back"),
                            Tr("%s: nee · {L}+{R}+{X} terug", "%s: no · {L}+{R}+{X} back"));
                    std::snprintf(msg, sizeof(msg), format, what);
                    coop::notify::Post(msg);
                }
            }
        }
    }

    coop::mail::Result OnMail(std::uint64_t id, const char* line) {
        using coop::mail::Result;
        const bool take = std::strncmp(line, "GIVT ", 5) == 0;
        int from = 0, end = 0;
        unsigned serial = 0, modFlags = 0;
        Entry e;
        if ((!take && std::strncmp(line, "GIVX ", 5) != 0)
                || std::sscanf(line + 5, "%d %u %d %47s %d %d %x %d%n", &from, &serial, &e.m_Type, e.m_Name, &e.m_Count, &e.m_Value,
                               &modFlags, &e.m_ModValue, &end) != 8
                || !ValidGift(e.m_Type, e.m_Name, e.m_Count, e.m_Value, modFlags, e.m_ModValue)
                || (coop::game::IsCooked(e.m_Type, e.m_Name) ? !ReadCook(line + 5 + end, e.m_Cook, e.m_Ingredients) : line[5 + end] != '\0')) {
            Logging.Log("[botw-coop] geven : onleesbare opdracht van de server overgeslagen (%.60s)", line);
            return Result::Done;
        }
        e.m_ModFlags = modFlags;
        std::snprintf(e.m_Id, sizeof(e.m_Id), "%s%u", take ? "geef" : "krijg", serial);
        /* Meestal ons eigen aanbod van daarnet ; na opnieuw starten of laden is er niets meer over. De partner kan intussen een
           ander nummer hebben. */
        Quick* q = nullptr;
        for (Quick& o : s_Quick)
            if (o.m_Step != QStep::Free && o.m_Serial == serial && o.m_Mail == 0 && IsOwn(o) == take && o.m_Step != QStep::Commit
                    && o.m_Step != QStep::Return && o.m_Step != QStep::Credit && std::strcmp(o.m_Item.m_Name, e.m_Name) == 0)
                q = &o;
        const bool offered = q != nullptr && q->m_Step == QStep::Offered;
        if (q == nullptr) {
            q = QuickFree();
            if (q == nullptr)
                return Result::Later;
            *q = Quick {};
            q->m_Peer = from;
            std::snprintf(q->m_From, sizeof(q->m_From), "%s", from != 0 ? coop::net_probe::Name(from).c : Tr("Je partner", "Your partner"));
        }
        q->m_Item = e;
        q->m_Type = e.m_Type;
        q->m_Serial = serial;
        q->m_SinceMs = coop::clock::NowMs();
        q->m_HeldShown = false;
        q->m_Mail = id;
        q->m_Step = take ? QStep::Take : QStep::Credit;
        if (offered)
            QuickOfferBannersDone();
        Logging.Log("[botw-coop] geven : opdracht %u, %s x%d %s", serial, e.m_Name, e.m_Count, take ? "is van de partner, weghalen" : "is voor ons, toevoegen");
        return Result::Busy;
    }

    int QuickReceiver(char* line) {
        int first = 0, second = 0, end = 0;
        if (std::sscanf(line, "@%d %n", &first, &end) == 1 && end > 0) {
            std::memmove(line, line + end, std::strlen(line + end) + 1);
            return first;
        }
        if (std::sscanf(line, "GIVR %d", &first) == 1)
            return first;
        if (std::sscanf(line, "GIVD %d %d", &first, &second) == 2)
            return second != 0 ? second : PartnerId();
        return 0;
    }

    const char* WhyNotGive(const coop::game::PouchEntry& item) {
        if (item.m_Name[0] == '\0' || !item.m_InInventory)
            return Tr("Wijs eerst een voorwerp aan", "Point at an item first");
        const bool armor = IsArmor(item.m_Type), stack = Stackable(item.m_Type);
        if (item.m_Type < 0 || item.m_Type > 31 || (GiveTypes & (1u << item.m_Type)) == 0 || IsBound(item.m_Name) || !ValidName(item.m_Name)
                || (!stack && !armor && item.m_Value <= 0) || (armor && (item.m_Value < 0 || item.m_Value > 15))
                || (coop::game::IsCooked(item.m_Type, item.m_Name) && !ValidCook(item.m_Cook)))
            return Tr("Dit voorwerp kun je niet geven", "You can't give this item");
        if (coop::game::IsPouchTemporary())
            return Tr("Tijdens deze proef kun je niets geven", "You can't give items during this trial");
        if (item.m_Equipped && armor)   /* een wapen, boog of schild gaat uit zijn handen zodra het menu dicht is */
            return Tr("Dit draag je nu · doe het eerst af", "You are using this · unequip it first");
        if (GiveLimit(item) < 1 && !armor)
            return Tr("Hier heb je er te weinig van", "You don't have enough of this");
        return nullptr;
    }

    int MaxGive(const coop::game::PouchEntry& item) {
        return Stackable(item.m_Type) && !coop::game::IsCooked(item.m_Type, item.m_Name) ? std::min(GiveLimit(item), MaxQuickBatch) : 1;
    }

    bool PushMenuPick(const MenuPick& pick) {
        const auto head = s_Picks.m_Head.load(std::memory_order_relaxed);
        if (head - s_Picks.m_Tail.load(std::memory_order_acquire) >= PickQueue::Size)
            return false;
        s_Picks.m_Items[head % PickQueue::Size] = pick;
        s_Picks.m_Head.store(head + 1, std::memory_order_release);
        return true;
    }

    bool MenuText(char* out, std::size_t cap) {
        static MenuLine s_Shown {};
        MenuLine line;
        if (s_MenuLine.TryLoad(line))
            s_Shown = line;
        if (s_Shown.m_Text[0] == '\0')
            return false;
        std::snprintf(out, cap, "%s", s_Shown.m_Text);
        return true;
    }

    LineResult OnLine(const char* line) {
        if (std::strncmp(line, "TXZ ", 4) == 0) {
            // Le relais confirme un solde déjà durable. Ce traitement ne touche pas à l'inventaire.
            char id[33] = {}, kind = 0;
            int end = 0;
            if (std::sscanf(line, "TXZ %32s %c%n", id, &kind, &end) == 2 && line[end] == '\0'
                    && (kind == 'D' || kind == 'C') && ValidId(id) && coop::saves::ConfirmSettlement(kind, id))
                Logging.Log("[botw-coop] transfers : markering %c %.8s afgehandeld, uit de volgende savegames gehaald", kind, id);
            return LineResult::Consumed;
        }
        if (std::strncmp(line, "GIVE ", 5) == 0 || std::strncmp(line, "GIVK ", 5) == 0 || std::strncmp(line, "GIVR ", 5) == 0 || std::strncmp(line, "GIVD ", 5) == 0
                || std::strncmp(line, "GIVF ", 5) == 0)
            return s_In.Push(line) ? LineResult::Consumed : LineResult::Retry;
        if (std::strncmp(line, "TXV ", 4) != 0 && std::strncmp(line, "TXA ", 4) != 0 && std::strncmp(line, "TXF ", 4) != 0
                && std::strncmp(line, "TXR ", 4) != 0 && std::strncmp(line, "TXP ", 4) != 0
                && std::strncmp(line, "TXT ", 4) != 0 && std::strncmp(line, "TXN ", 4) != 0)
            return LineResult::Ignored;
        return s_In.Push(line) ? LineResult::Consumed : LineResult::Retry;
    }

    bool PopOutgoing(char* out, std::size_t cap) {
        return s_Out.Pop(out, cap);
    }

    bool PopQuickOutgoing(char* out, std::size_t cap) {
        return s_QuickOut.Pop(out, cap);
    }

    void QuickSent(const char* line, bool ok) {
        if (const std::uint32_t serial = CommitSerial(line))
            (ok ? s_CommitSent : s_CommitDropped).Push(serial);
    }

    void DropQuickOutgoing() {
        char stale[176];
        while (s_QuickOut.Pop(stale, sizeof(stale)))
            QuickSent(stale, false);
    }

    void OnDisconnect() {
        g_Ledger.store(false, std::memory_order_release);
        /* Snel geven : oude regels weg (zelfde fil als de lezer), open aanbiedingen vervallen, een niet verzonden besluit gaat terug naar de gever. */
        DropQuickOutgoing();
        s_QuickReset.store(true, std::memory_order_release);
    }

    bool OfferAnswerable() { return s_Answerable.load(std::memory_order_relaxed); }

    bool AnswerHeld(bool yes) {
        if (!OfferAnswerable() || coop::tpa::HasIncoming())
            return false;
        s_Answer.store(yes ? 1 : 2, std::memory_order_release);
        return true;
    }

    std::uint64_t FilterPad(std::uint64_t buttons) {
        /* Actief met logboek of met een partner in de sessie (een aanbod aannemen). */
        const bool active = g_Ledger.load(std::memory_order_relaxed) || PartnerId() != 0;
        const auto actions = (buttons & TradeChord) == TradeChord && active ? buttons & ActionButtons : 0;
        if (s_Pressed.exchange(actions, std::memory_order_relaxed) != actions && actions != 0 && (actions & (actions - 1)) == 0)
            s_Actions.fetch_or(actions, std::memory_order_release);
        /* L+R tenus ensemble ne vont jamais au jeu tant que le journal est actif : sinon, pendant que le joueur cherche la
           troisieme touche, L activait la rune (essai eq2 : appareil photo ouvert chez J2). Le tout premier appui seul
           peut encore passer une ou deux images avant que le second bouton soit enfonce. */
        if ((buttons & TradeChord) == TradeChord && active)
            return buttons & ~(TradeChord | actions);
        return buttons;
    }

    void OnFrame() {
        char line[176];
        for (int guard = 0; guard < 16 && s_In.Pop(line, sizeof(line)); guard++)
            Handle(line);
        const auto action = s_Actions.exchange(0, std::memory_order_acquire);
        /* Meet quest_share net wat een gesprek opleverde, dan zou een cadeau als beloning tellen. */
        const bool canTouch = CanTouchInventory() && !coop::game::IsPouchTemporary() && !coop::quest_share::Measuring();
        QuickTick(canTouch);
        QuickGotTick();
        BasketTick(canTouch);
        AnswerTick(canTouch);
        if (!canTouch)
            return;
        if ((action == Accept || action == Decline) && OpenOffer() != nullptr) {
            QuickAnswer(*OpenOffer(), action == Accept);
        } else if ((action == Accept || action == Decline) && !g_Ledger.load(std::memory_order_acquire)) {
            coop::notify::Post(Tr("Geen aanbod in afwachting", "No pending offer"));
        } else if (action == Accept || action == Decline || action == Reclaim) {
            ChooseOffer(action);
        }
        static char presented[33] = {};
        const bool ledger = g_Ledger.load(std::memory_order_acquire);
        if (Entry* offer = ledger ? FirstOffer(false) : nullptr) {
            if (std::strcmp(presented, offer->m_Id) != 0) {
                std::memcpy(presented, offer->m_Id, sizeof(presented));
                char msg[288];
                char what[128];
                DescribeItem(what, sizeof(what), Label(*offer), offer->m_Count, offer->m_Value, offer->m_ModFlags, offer->m_ModValue, coop::config::g_English);
                char format[160];
                FitKeys(what, format, Tr("Aanbod: %s · {L}+{R}+{A} ja · {L}+{R}+{B} nee", "Offer: %s · {L}+{R}+{A} yes · {L}+{R}+{B} no"),
                        Tr("%s · {L}+{R}+{A} ja / {B} nee", "%s · {L}+{R}+{A} yes / {B} no"));
                std::snprintf(msg, sizeof(msg), format, what);
                coop::notify::Post(msg);
            }
        } else {
            presented[0] = '\0';
        }
        const auto now = coop::clock::NowMs();
        const auto loaded = coop::saves::ReadEvents().m_Loaded;
        for (Entry& e : s_Entries) {
            if (ledger && e.m_Step == Step::Credit)
                Credit(e);
            else if (ledger && e.m_Step == Step::Claiming && now >= e.m_RetryAt && e.m_LoadEpoch == loaded) {
                Send("TXC %.32s\n", e.m_Id);
                e.m_RetryAt = now + 1500;
            }
        }
    }

}
