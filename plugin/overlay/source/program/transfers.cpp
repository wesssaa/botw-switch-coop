#include "transfers.hpp"
#include "trade_description.hpp"

#include "clock.hpp"
#include "config.hpp"
#include "cutscene.hpp"
#include "game.hpp"
#include "net_probe.hpp"
#include "notify.hpp"
#include "saves.hpp"
#include "session.hpp"
#include "sha256.hpp"

#include "lib.hpp"
#include <lib/log/logger_mgr.hpp>

#include <cstdarg>
#include <cstdint>
#include <cstdio>
#include <cstring>

using coop::config::Tr;

namespace coop::transfers {

    namespace {

        /* ---- Files de lignes entre le fil reseau et le fil du jeu (un ecrivain, un lecteur chacune) ---- */
        struct LineQueue {
            static constexpr std::uint32_t Size = 64;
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
        LineQueue s_In, s_Out;
        LineQueue s_QuickOut;  /* snel geven (GIVE, GIVR, GIVD) : ook zonder logboek verzonden */

        constexpr int MaterialType = 7;
        constexpr int MaxEntries = 32;
        constexpr std::uint64_t TradeChord = (1ull << 6) | (1ull << 7); /* L + R */
        constexpr std::uint64_t Accept = 1ull << 0, Decline = 1ull << 1, Reclaim = 1ull << 2, Offer = 1ull << 3;
        constexpr std::uint64_t Previous = 1ull << 12, Next = 1ull << 14, More = 1ull << 13, Less = 1ull << 15;
        constexpr std::uint64_t ActionButtons = Accept | Decline | Reclaim | Offer | Previous | Next | More | Less;
        std::atomic<std::uint64_t> s_Pressed {0}, s_Actions {0};
        /* Types d'objets echangeables : 0 arme, 1 arc, 3 bouclier (un exemplaire, durabilite et bonus gardes), 7 materiau. */
        constexpr std::uint32_t TradeTypes = (1u << 0) | (1u << 1) | (1u << 3) | (1u << MaterialType);
        constexpr int MaxBatch = 99;
        /* Snel geven : ook pijlen (2) en voedsel (8), als stapel ; hoogstens 999 per aanbod. */
        constexpr int ArrowType = 2, FoodType = 8;
        constexpr std::uint32_t QuickTypes = TradeTypes | (1u << ArrowType) | (1u << FoodType);
        constexpr int MaxQuickBatch = 999;

        bool Stackable(int type) {
            return type == MaterialType || type == ArrowType || type == FoodType;
        }

        /* Gekookte gerechten en elixers (Item_Cook_*) dragen hartjes en effect die we niet kunnen meesturen : niet geven. */
        bool Giftable(int type, const char* name) {
            return type != FoodType || std::strncmp(name, "Item_Cook_", 10) != 0;
        }

        /* Partner in de sessie (id van de relay), 0 als er niemand is. */
        int PartnerId() {
            return coop::session::g_Remote.Id();
        }

        coop::game::PouchEntry s_Sel {};  /* objet choisi (nom, type, durabilite, bonus) */
        int s_Quantity = 1;              /* quantite proposee pour un materiau */

        enum class Role : std::uint8_t { None, Giver, Receiver };
        enum class Step : std::uint8_t {
            Idle,
            AwaitIntent,   /* donneur : objet retire, marqueur D pose, TXO envoye */
            Restore,       /* donneur : TXO refuse, objet a rendre quand aucune sauvegarde n'est en cours */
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
        };
        Entry s_Entries[MaxEntries];
        std::uint32_t s_Counter = 0;

        std::uint32_t Crc32(const char* s) {
            std::uint32_t crc = 0xffffffffu;
            for (; *s; ++s) {
                crc ^= static_cast<unsigned char>(*s);
                for (int i = 0; i < 8; i++)
                    crc = (crc >> 1) ^ ((crc & 1) ? 0xedb88320u : 0u);
            }
            return ~crc;
        }

        const char* Label(const char* name) {
            const char* label = coop::config::ItemNameFor(Crc32(name));
            if (label != nullptr)
                return label;
            /* Pijlen staan niet in de namenlijst (item-names.bin) : vaste namen. */
            static const struct { const char* m_Actor; const char* m_Nl; const char* m_En; } Arrows[] = {
                { "NormalArrow", "Pijl", "Arrow" }, { "FireArrow", "Vuurpijl", "Fire Arrow" },
                { "IceArrow", "IJspijl", "Ice Arrow" }, { "ElectricArrow", "Schokpijl", "Shock Arrow" },
                { "BombArrow_A", "Bompijl", "Bomb Arrow" }, { "AncientArrow", "Oerpijl", "Ancient Arrow" },
            };
            for (const auto& a : Arrows)
                if (std::strcmp(name, a.m_Actor) == 0)
                    return Tr(a.m_Nl, a.m_En);
            return name;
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

        void NewId(char out[33]) {
            coop::sha256::Hasher h;
            const char* profile = coop::saves::ProfileId();
            const auto now = coop::clock::NowUs();
            const auto n = ++s_Counter;
            if (profile)
                h.Update(profile, 32);
            h.Update(&now, sizeof(now));
            h.Update(&n, sizeof(n));
            char hex[65];
            h.FinishHex(hex);
            std::memcpy(out, hex, 32);
            out[32] = '\0';
        }

        /* Moment ou l'inventaire peut changer : monde charge, pas de cinematique, pas de sauvegarde en cours. */
        bool CanTouchInventory() {
            return coop::game::IsWorldReady() && !coop::cutscene::IsEventActive() && !coop::saves::SaveBusy();
        }

        constexpr int PouchLimit = 420;
        coop::game::PouchEntry s_Pouch[PouchLimit];

        /* Exemplaires de l'objet dans l'inventaire : pile d'un materiau, ou equipements de meme nom, durabilite et bonus. */
        int CountOf(const char* name, int value, std::uint32_t modFlags, std::int32_t modValue) {
            const int n = coop::game::ReadPouch(s_Pouch, PouchLimit, QuickTypes);
            if (n < 0)
                return -1;
            int count = 0;
            for (int i = 0; i < n; i++) {
                const auto& p = s_Pouch[i];
                if (std::strcmp(p.m_Name, name) != 0)
                    continue;
                if (Stackable(p.m_Type) && value == 0)
                    count += p.m_Value;
                else if (!Stackable(p.m_Type) && value > 0 && p.m_Value == value && p.m_Bonus.m_Flags == modFlags
                         && p.m_Bonus.m_Value == modValue)
                    count++;
            }
            return count;
        }

        int CountOf(const Entry& e) {
            return CountOf(e.m_Name, e.m_Value, e.m_ModFlags, e.m_ModValue);
        }

        bool SameItem(const coop::game::PouchEntry& a, const coop::game::PouchEntry& b) {
            return std::strcmp(a.m_Name, b.m_Name) == 0 && a.m_Type == b.m_Type
                   && (Stackable(a.m_Type) || (a.m_Value == b.m_Value && a.m_Bonus.m_Flags == b.m_Bonus.m_Flags
                                                    && a.m_Bonus.m_Value == b.m_Bonus.m_Value));
        }

        /* Van een uitgeruste stapel (pijlen) blijft er altijd een over : het spel haalt een uitgerust voorwerp niet weg. */
        int GiveLimit(const coop::game::PouchEntry& p) {
            return p.m_Equipped && Stackable(p.m_Type) ? p.m_Value - 1 : p.m_Value;
        }

        /* Choix de l'objet a proposer : materiaux et equipements non equipes, dans l'ordre de l'inventaire. */
        /* Met partner in de sessie : snel geven (ook pijlen en voedsel) ; anders het logboek (materialen, wapens). */
        const coop::game::PouchEntry* SelectItem(int direction) {
            const bool quick = PartnerId() != 0;
            const int n = coop::game::ReadPouch(s_Pouch, PouchLimit, quick ? QuickTypes : TradeTypes);
            int selected = -1, available = 0;
            for (int i = 0; i < n; i++) {
                const auto& p = s_Pouch[i];
                /* Een uitgeruste pijlenstapel mag : de stapel wordt alleen kleiner. */
                if (GiveLimit(p) < 1 || (p.m_Equipped && !Stackable(p.m_Type)) || !ValidName(p.m_Name) || !Giftable(p.m_Type, p.m_Name))
                    continue;
                s_Pouch[available] = p;
                if (SameItem(s_Sel, p))
                    selected = available;
                available++;
            }
            if (available == 0)
                return nullptr;
            selected = selected < 0 ? 0 : (selected + direction + available) % available;
            if (!SameItem(s_Sel, s_Pouch[selected]))
                s_Quantity = 1;
            s_Sel = s_Pouch[selected];
            if (Stackable(s_Sel.m_Type) && s_Quantity > GiveLimit(s_Sel))
                s_Quantity = GiveLimit(s_Sel);
            if (direction != 0) {
                char what[128], msg[192];
                DescribeItem(what, sizeof(what), Label(s_Sel.m_Name), Stackable(s_Sel.m_Type) ? s_Quantity : 1,
                             Stackable(s_Sel.m_Type) ? 0 : s_Sel.m_Value, s_Sel.m_Bonus.m_Flags, s_Sel.m_Bonus.m_Value, coop::config::g_English);
                std::snprintf(msg, sizeof(msg), quick ? Tr("%s · L+R+Y geven", "%s · L+R+Y to give")
                                                      : Tr("%s · L+R+Y aanbieden", "%s · L+R+Y to offer"), what);
                coop::notify::Post(msg);
            }
            return &s_Sel;
        }

        void ChangeQuantity(int delta) {
            const auto* sel = SelectItem(0);
            if (sel == nullptr || !Stackable(sel->m_Type)) {
                coop::notify::Post(Tr("Aantal kiezen kan alleen bij stapels", "Amount only works for stacks"));
                return;
            }
            const int cap = PartnerId() != 0 ? MaxQuickBatch : MaxBatch;
            const int limit = GiveLimit(*sel) < cap ? GiveLimit(*sel) : cap;
            /* Per 1 tot 10, daarna per 10 (pijlen en grote stapels zonder honderd keer drukken). */
            delta *= (delta > 0 ? s_Quantity >= 10 : s_Quantity > 10) ? 10 : 1;
            s_Quantity = s_Quantity + delta < 1 ? 1 : (s_Quantity + delta > limit ? limit : s_Quantity + delta);
            char what[128], msg[192];
            DescribeItem(what, sizeof(what), Label(sel->m_Name), s_Quantity, 0, 0, 0, coop::config::g_English);
            std::snprintf(msg, sizeof(msg), Tr("Aantal: %s · L+R+Y om aan te bieden", "Amount: %s · L+R+Y to offer"), what);
            coop::notify::Post(msg);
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

        void SendIntent(const Entry& e) {
            char line[176];
            std::snprintf(line, sizeof(line), "TXO %.32s %.47s %d %d %x %d\n", e.m_Id, e.m_Name, e.m_Count, e.m_Value, e.m_ModFlags,
                          e.m_ModValue);
            s_Out.Push(line);
        }

        /* Logboek (zonder partner in de sessie) : bewaring tot de volgende save, alleen materialen en wapens. */
        void LedgerGive() {
            if (!CanExchange())
                return;
            const auto* sel = SelectItem(0);
            if (sel == nullptr) {
                coop::notify::Post(Tr("Geen voorwerp om aan te bieden", "No item to offer"));
                return;
            }
            const coop::game::PouchEntry item = *sel;
            if ((TradeTypes & (1u << item.m_Type)) == 0)
                return;
            const bool equipment = item.m_Type != MaterialType;
            int count = equipment ? 1 : (s_Quantity < item.m_Value ? s_Quantity : item.m_Value);
            if (count > MaxBatch)
                count = MaxBatch;
            const int value = equipment ? item.m_Value : 0;
            const auto flags = equipment ? item.m_Bonus.m_Flags : 0u;
            const auto modValue = equipment ? item.m_Bonus.m_Value : 0;
            const int before = CountOf(item.m_Name, value, flags, modValue);
            if (before < count)
                return;
            char id[33];
            NewId(id);
            Entry* e = Allocate(id);
            if (e == nullptr) {
                coop::notify::Post(Tr("Te veel ruilacties tegelijk", "Too many trades at once"));
                return;
            }
            if (!coop::saves::AddMarker('D', id, item.m_Name, count, value, flags, modValue)) {
                *e = Entry {};
                coop::notify::Post(Tr("Ruilen kan niet: te veel open ruilacties", "Trading unavailable: too many open trades"));
                return;
            }
            /* Debit : l'exemplaire exact pour un equipement (non equipe, meme durabilite et bonus), sinon la pile. */
            int removed = 0, b = -1, a = -1;
            for (; removed < count; removed++) {
                std::uintptr_t target = 0;
                if (equipment && (target = coop::game::FindPouchWeapon(item.m_Name, value, item.m_Bonus)) == 0)
                    break;
                if (!coop::game::RemoveInventoryItem(item.m_Name, target, b, a))
                    break;
            }
            if (removed != count || CountOf(item.m_Name, value, flags, modValue) != before - count) {
                /* Debit incomplet : on rend ce qui est parti (rien n'a ete annonce au relais). */
                for (int i = 0; i < removed; i++)
                    coop::game::AddInventoryItem(item.m_Name, equipment ? value : 1, b, a, equipment ? &item.m_Bonus : nullptr);
                coop::game::SavePouchToGameData();
                coop::saves::RemoveMarker('D', id);
                *e = Entry {};
                coop::notify::Post(Tr("Niet bevestigd: kijk in je inventaris", "Not confirmed: check your inventory"));
                Logging.Log("[botw-coop] transfers : verwijdering van %s x%d niet bevestigd (%d verwijderd)", item.m_Name, count, removed);
                return;
            }
            coop::game::SavePouchToGameData();
            std::snprintf(e->m_Name, sizeof(e->m_Name), "%s", item.m_Name);
            e->m_Count = count;
            e->m_Value = value;
            e->m_ModFlags = flags;
            e->m_ModValue = modValue;
            e->m_Role = Role::Giver;
            e->m_Step = Step::AwaitIntent;
            e->m_SinceMs = coop::clock::NowMs();
            e->m_LoadEpoch = coop::saves::ReadEvents().m_Loaded;
            SendIntent(*e);
            e->m_RetryAt = e->m_SinceMs + 1500;
            if (!equipment)
                s_Quantity = 1;
            Logging.Log("[botw-coop] transfers : gift %.8s van %s x%d (duurzaamheid %d, bonus %x/%d), verzonden bij de volgende savegame",
                        id, item.m_Name, count, value, flags, modValue);
            char what[128], msg[192];
            DescribeItem(what, sizeof(what), Label(item.m_Name), count, value, flags, modValue, coop::config::g_English);
            std::snprintf(msg, sizeof(msg), Tr("%s · aangeboden bij volgende save", "%s · offered at next save"), what);
            coop::notify::Post(msg);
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
            const bool equipment = e.m_Value > 0;
            if (before >= 0 && (equipment || before + e.m_Count <= 999)) {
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

        void Restore(Entry& e) {
            if (e.m_LoadEpoch != coop::saves::ReadEvents().m_Loaded || !coop::saves::HasMarker('D', e.m_Id)) {
                e.m_Step = Step::Done;
                return;
            }
            if (!AddItems(e))
                return;
            coop::saves::RemoveMarker('D', e.m_Id);
            Logging.Log("[botw-coop] transfers : gift %.8s geweigerd, %s teruggegeven", e.m_Id, e.m_Name);
            char msg[96];
            std::snprintf(msg, sizeof(msg), Tr("Ruil geweigerd: %s terug", "Trade declined: %s returned"), Label(e.m_Name));
            coop::notify::Post(msg);
            e.m_Step = Step::Done;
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
            DescribeItem(what, sizeof(what), Label(e.m_Name), e.m_Count, e.m_Value, e.m_ModFlags, e.m_ModValue, coop::config::g_English);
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
         *  ontvanger : banner, L+R+A -> GIVR <gever> <nr> 1, L+R+B -> GIVR <gever> <nr> 0 ;
         *  gever     : op GIVR 1 binnen 60 s -> voorwerp uit de inventaris, dan GIVD <nr> <ontvanger> 1 (de ontvanger
         *              voegt het dan pas toe) ; op nee, na 60 s, of als de partner weggaat vervalt het aanbod
         *              (GIVD <nr> 0 0 bij verlopen, of als het voorwerp er niet meer is).
         *  De relay zet het id van de afzender voor elke regel. Pas na GIVD 1 krijgt de ontvanger het voorwerp :
         *  een te laat ja geeft geen dubbel voorwerp. */
        constexpr int QuickSlots = 8;
        constexpr std::uint64_t QuickTimeoutMs = 60000;
        constexpr std::uint64_t QuickDebitMs = 40000;   /* na het ja : korter dan de ontvanger op ons besluit wacht (oudere versie : 60 s) */
        constexpr std::uint64_t QuickAcceptMs = 120000; /* ontvanger : zo lang na zijn ja ; de gever hapert misschien */
        enum class QStep : std::uint8_t { Free, Sent, Agreed, Commit, Return, Offered, Accepting, Credit };
        struct Quick {
            Entry m_Item;                  /* naam, aantal, duurzaamheid, bonus ; m_RetryAt / m_BlockedShown voor AddItems ;
                                              m_LoadEpoch : laadbeurten bij het aanbieden */
            std::uint32_t m_SaveEpoch = 0; /* gever : opgeslagen punten bij het afschrijven */
            QStep m_Step = QStep::Free;
            int m_Type = 0;
            int m_Peer = 0;                /* gever : ontvanger-partner bij verzenden ; ontvanger : gever */
            std::uint32_t m_Serial = 0;
            std::uint64_t m_SinceMs = 0;
            bool m_Shown = false;          /* ontvanger : banner getoond */
            char m_From[40] = {};          /* naam van de andere speler, voor de banners */
        };
        Quick s_Quick[QuickSlots];
        std::uint32_t s_QuickSerial = 0;
        std::atomic<bool> s_QuickReset { false };  /* fil reseau -> fil du jeu : verbinding verbroken */

        /* Gever, stap Commit : GIVD <nr> <ontvanger> 1 staat in de wachtrij. Het voorwerp is pas weg als de regel echt
           naar de relay gaat (PopQuickOutgoing) ; gooit OnDisconnect hem weg, dan krijgt de gever het terug (anders was
           het voor allebei kwijt). Fil reseau -> fil du jeu, een schrijver. */
        struct SerialRing {
            static constexpr std::uint32_t Size = 32;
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

        void QuickDescribe(const Quick& q, char* out, std::size_t cap) {
            DescribeItem(out, cap, Label(q.m_Item.m_Name), q.m_Item.m_Count, q.m_Item.m_Value, q.m_Item.m_ModFlags,
                         q.m_Item.m_ModValue, coop::config::g_English);
        }

        /* Lengte in tekens (UTF-8), zoals de banner telt. */
        std::size_t Utf8Length(const char* s) {
            std::size_t n = 0;
            for (; *s; ++s)
                if ((static_cast<unsigned char>(*s) & 0xc0) != 0x80)
                    n++;
            return n;
        }

        Quick* QuickFree() {
            for (Quick& q : s_Quick)
                if (q.m_Step == QStep::Free)
                    return &q;
            return nullptr;
        }

        Quick* QuickFind(bool giver, int peer, std::uint32_t serial) {
            for (Quick& q : s_Quick) {
                if (q.m_Step == QStep::Free || q.m_Serial != serial)
                    continue;
                const bool own = q.m_Step == QStep::Sent || q.m_Step == QStep::Agreed || q.m_Step == QStep::Commit || q.m_Step == QStep::Return;
                if (own == giver && (giver || q.m_Peer == peer))
                    return &q;
            }
            return nullptr;
        }

        /* Oudste aanbod van de partner waarop nog geen antwoord is gegeven. */
        Quick* QuickFirstOffer() {
            Quick* first = nullptr;
            for (Quick& q : s_Quick)
                if (q.m_Step == QStep::Offered && (first == nullptr || q.m_SinceMs < first->m_SinceMs))
                    first = &q;
            return first;
        }

        /* Gever : het voorwerp uit de inventaris halen, het exacte wapen (niet uitgerust, zelfde duurzaamheid en bonus) of
           een deel van de stapel. Onwaar : niets veranderd (niet meer aanwezig, of teruggezet). */
        bool QuickDebit(const Entry& e) {
            const bool equipment = e.m_Value > 0;
            const coop::game::WeaponBonus bonus { e.m_ModFlags, e.m_ModValue };
            const int before = CountOf(e);
            if (before < e.m_Count)
                return false;
            int removed = !equipment && coop::game::ReduceEquippedStack(e.m_Name, e.m_Count) ? e.m_Count : 0, b = -1, a = -1;
            for (; removed < e.m_Count; removed++) {
                std::uintptr_t target = 0;
                if (equipment && (target = coop::game::FindPouchWeapon(e.m_Name, e.m_Value, bonus)) == 0)
                    break;
                if (!coop::game::RemoveInventoryItem(e.m_Name, target, b, a))
                    break;
            }
            const int after = CountOf(e);
            const bool ok = removed == e.m_Count && after == before - e.m_Count;
            if (!ok) {
                /* Alleen terugzetten wat echt weg is : bij een stapel meldt removeItem niet of er iets af ging. */
                const int missing = after < 0 ? 0 : before - after;
                if (missing > 0)
                    coop::game::AddInventoryItem(e.m_Name, equipment ? e.m_Value : missing, b, a, equipment ? &bonus : nullptr);
                Logging.Log("[botw-coop] geven : verwijdering van %s x%d niet bevestigd (%d verwijderd)", e.m_Name, e.m_Count, removed);
            }
            if (removed > 0)
                coop::game::SavePouchToGameData();
            return ok;
        }

        /* Aanbod van ons vervalt voor het afschrijven : het voorwerp is nooit weg geweest. */
        void QuickKept(Quick& q, const char* format) {
            char what[128], msg[192];
            QuickDescribe(q, what, sizeof(what));
            std::snprintf(msg, sizeof(msg), format, what);
            coop::notify::Post(msg);
            q = Quick {};
        }

        void QuickGive() {
            const int partner = PartnerId();
            const auto* sel = SelectItem(0);
            if (sel == nullptr) {
                coop::notify::Post(Tr("Geen voorwerp om te geven", "No item to give"));
                return;
            }
            const coop::game::PouchEntry item = *sel;
            const bool equipment = !Stackable(item.m_Type);
            int count = equipment ? 1 : (s_Quantity < GiveLimit(item) ? s_Quantity : GiveLimit(item));
            if (count > MaxQuickBatch)
                count = MaxQuickBatch;
            const int value = equipment ? item.m_Value : 0;
            const auto flags = equipment ? item.m_Bonus.m_Flags : 0u;
            const auto modValue = equipment ? item.m_Bonus.m_Value : 0;
            Quick* q = QuickFree();
            if (q == nullptr) {
                coop::notify::Post(Tr("Te veel cadeaus tegelijk · even wachten", "Too many gifts at once · wait a bit"));
                return;
            }
            const int have = CountOf(item.m_Name, value, flags, modValue) - (item.m_Value - GiveLimit(item));
            if (count < 1 || have < count)
                return;
            /* Wat al aangeboden is, ligt nog in de inventaris : niet nog eens aanbieden. */
            int offered = 0;
            for (const Quick& o : s_Quick)
                if ((o.m_Step == QStep::Sent || o.m_Step == QStep::Agreed) && std::strcmp(o.m_Item.m_Name, item.m_Name) == 0
                        && o.m_Item.m_Value == value && o.m_Item.m_ModFlags == flags && o.m_Item.m_ModValue == modValue)
                    offered += o.m_Item.m_Count;
            if (have - offered < count) {
                coop::notify::Post(Tr("Al aangeboden · wacht op antwoord", "Already offered · awaiting answer"));
                return;
            }
            *q = Quick {};
            std::snprintf(q->m_Item.m_Name, sizeof(q->m_Item.m_Name), "%s", item.m_Name);
            q->m_Item.m_Count = count;
            q->m_Item.m_Value = value;
            q->m_Item.m_ModFlags = flags;
            q->m_Item.m_ModValue = modValue;
            q->m_Type = item.m_Type;
            q->m_Peer = partner;
            if (s_QuickSerial == 0)
                s_QuickSerial = static_cast<std::uint32_t>(coop::clock::NowMs() % 1000000u) * 16u;
            q->m_Serial = ++s_QuickSerial;
            q->m_SinceMs = coop::clock::NowMs();
            q->m_Item.m_LoadEpoch = coop::saves::ReadEvents().m_Loaded;
            q->m_Step = QStep::Sent;
            std::snprintf(q->m_From, sizeof(q->m_From), "%s", coop::net_probe::Name(partner).c);
            std::snprintf(q->m_Item.m_Id, sizeof(q->m_Item.m_Id), "geef%u", q->m_Serial);
            QuickSend("GIVE %u %d %s %d %d %x %d\n", q->m_Serial, q->m_Type, item.m_Name, count, value, flags, modValue);
            if (!equipment)
                s_Quantity = 1;
            Logging.Log("[botw-coop] geven : aanbod %u aan J%d: %s x%d (duurzaamheid %d, bonus %x/%d)", q->m_Serial, partner,
                        item.m_Name, count, value, flags, modValue);
            char what[128], msg[192];
            QuickDescribe(*q, what, sizeof(what));
            std::snprintf(msg, sizeof(msg), Tr("%s voor %s · wacht op ja", "%s for %s · awaiting yes"), what, q->m_From);
            coop::notify::Post(msg);
        }

        /* De banners van aanbiedingen die nog wachten, gaan weg (beantwoord, verlopen, gever weg) ; een ander open aanbod
           wordt daarna opnieuw getoond. */
        void QuickOfferBannersDone() {
            coop::notify::Cancel(coop::notify::TagGiveOffer);
            for (Quick& o : s_Quick)
                if (o.m_Step == QStep::Offered)
                    o.m_Shown = false;
        }

        void QuickAnswer(Quick& q, bool yes) {
            /* Stapel die boven 999 zou komen : niet aannemen (het voorwerp zou bij ons blijven wachten en verloren gaan
               als het spel sluit). Het aanbod blijft open : plek maken en opnieuw L+R+A, of nee zeggen. */
            if (yes && Stackable(q.m_Type)) {
                const int have = CountOf(q.m_Item);
                if (have >= 0 && have + q.m_Item.m_Count > 999) {
                    char msg[96];
                    std::snprintf(msg, sizeof(msg), Tr("Geen plek: al %d, max 999", "No room: have %d, max 999"), have);
                    coop::notify::Post(msg);
                    Logging.Log("[botw-coop] geven : aanbod %u niet aangenomen, %s %d + %d > 999", q.m_Serial, q.m_Item.m_Name,
                                have, q.m_Item.m_Count);
                    return;
                }
            }
            QuickSend("GIVR %d %u %d\n", q.m_Peer, q.m_Serial, yes ? 1 : 0);
            QuickOfferBannersDone();
            Logging.Log("[botw-coop] geven : aanbod %u van J%d %s", q.m_Serial, q.m_Peer, yes ? "aangenomen" : "geweigerd");
            char msg[96];
            if (yes) {
                q.m_Step = QStep::Accepting;
                q.m_SinceMs = coop::clock::NowMs();
                coop::notify::Post(Tr("Aangenomen · even wachten", "Accepted · one moment"));
            } else {
                std::snprintf(msg, sizeof(msg), Tr("Geweigerd · terug naar %s", "Declined · back to %s"), q.m_From);
                coop::notify::Post(msg);
                q = Quick {};
            }
        }

        /* GIVE, GIVR, GIVD van de relay (met het id van de afzender ervoor). Waar als de regel van ons is. */
        bool QuickHandle(const char* line) {
            int from = 0, type = 0, count = 0, durability = 0, modValue = 0, other = 0, answer = 0, end = 0;
            unsigned serial = 0, modFlags = 0;
            char name[48] = {};
            const int local = coop::session::g_LocalId;
            if (std::strncmp(line, "GIVE ", 5) == 0) {
                if (std::sscanf(line, "GIVE %d %u %d %47s %d %d %x %d%n", &from, &serial, &type, name, &count, &durability,
                                &modFlags, &modValue, &end) != 8 || line[end] != '\0')
                    return true;
                const bool equipment = !Stackable(type);
                if (from <= 0 || from == local || serial == 0 || type < 0 || type > 31 || (QuickTypes & (1u << type)) == 0
                        || !ValidName(name) || !Giftable(type, name) || count < 1 || count > MaxQuickBatch
                        || (equipment && (count != 1 || durability <= 0)) || (!equipment && (durability != 0 || modFlags != 0 || modValue != 0)))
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
                q->m_Type = type;
                q->m_Peer = from;
                q->m_Serial = serial;
                q->m_SinceMs = coop::clock::NowMs();
                q->m_Step = QStep::Offered;
                std::snprintf(q->m_From, sizeof(q->m_From), "%s", coop::net_probe::Name(from).c);
                Logging.Log("[botw-coop] geven : J%d biedt %s x%d aan (aanbod %u)", from, name, count, serial);
                return true;
            }
            if (std::strncmp(line, "GIVR ", 5) == 0) {
                /* GIVR <ontvanger> <gever> <nr> <0|1> */
                if (std::sscanf(line, "GIVR %d %d %u %d%n", &from, &other, &serial, &answer, &end) != 4 || line[end] != '\0'
                        || other != local || from <= 0)
                    return true;
                Quick* q = QuickFind(true, from, serial);
                /* Het ja is al verwerkt : een dubbel antwoord mag het besluit niet intrekken. */
                if (q != nullptr && q->m_Peer == from && (q->m_Step == QStep::Agreed || q->m_Step == QStep::Commit))
                    return true;
                if (q == nullptr || q->m_Step != QStep::Sent || q->m_Peer != from) {
                    if (answer == 1)
                        QuickSend("GIVD %u %d 0\n", serial, from);  /* te laat : het aanbod is al vervallen */
                    Logging.Log("[botw-coop] geven : late reactie van J%d op aanbod %u genegeerd", from, serial);
                    return true;
                }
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
                coop::notify::Post(msg);
                return true;
            }
            return false;
        }

        /* Fil du jeu, chaque image : banners, termijnen, teruggeven en toevoegen (alleen als canTouch). */
        void QuickTick(bool canTouch) {
            const auto now = coop::clock::NowMs();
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
                        QuickDescribe(q, what, sizeof(what));
                        if (pass == 0) {
                            Logging.Log("[botw-coop] geven : besluit %u verzonden, %s x%d is van J%d", serial, q.m_Item.m_Name,
                                        q.m_Item.m_Count, q.m_Peer);
                            std::snprintf(msg, sizeof(msg), Tr("%s nam %s aan", "%s accepted %s"), q.m_From, what);
                            coop::notify::Post(msg);
                            q = Quick {};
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
                        if (reset || partner != q.m_Peer) {
                            Logging.Log("[botw-coop] geven : partner weg, aanbod %u vervalt", q.m_Serial);
                            QuickKept(q, kept);
                        } else if (q.m_Item.m_LoadEpoch != coop::saves::ReadEvents().m_Loaded) {
                            /* Een save wordt geladen : nu afschrijven zou in de oude wereld zijn en het voorwerp verdubbelen. */
                            Logging.Log("[botw-coop] geven : aanbod %u vervalt, save geladen", q.m_Serial);
                            QuickSend("GIVD %u 0 0\n", q.m_Serial);
                            QuickKept(q, kept);
                        } else if (now - q.m_SinceMs >= (agreed ? QuickDebitMs : QuickTimeoutMs)) {
                            Logging.Log("[botw-coop] geven : aanbod %u verlopen, voorwerp blijft bij ons", q.m_Serial);
                            QuickSend("GIVD %u 0 0\n", q.m_Serial);
                            QuickKept(q, kept);
                        } else if (agreed && canTouch) {
                            if (!QuickDebit(q.m_Item)) {
                                Logging.Log("[botw-coop] geven : aanbod %u vervalt, %s x%d niet meer aanwezig", q.m_Serial,
                                            q.m_Item.m_Name, q.m_Item.m_Count);
                                QuickSend("GIVD %u 0 0\n", q.m_Serial);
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
                        if (!canTouch || oldWorld || !AddItems(q.m_Item))
                            break;
                        Logging.Log("[botw-coop] geven : %s x%d teruggegeven (aanbod %u)", q.m_Item.m_Name, q.m_Item.m_Count, q.m_Serial);
                        QuickDescribe(q, what, sizeof(what));
                        std::snprintf(msg, sizeof(msg), Tr("Niet verstuurd, terug: %s", "Not sent, returned: %s"), what);
                        coop::notify::Post(msg);
                        q = Quick {};
                        break;
                    case QStep::Offered:
                    case QStep::Accepting:
                        if (reset || partner != q.m_Peer) {
                            Logging.Log("[botw-coop] geven : gever J%d weg, aanbod %u vervalt", q.m_Peer, q.m_Serial);
                            std::snprintf(msg, sizeof(msg), Tr("%s is weg · aanbod vervallen", "%s left · offer cancelled"), q.m_From);
                            const bool offered = q.m_Step == QStep::Offered;
                            q = Quick {};
                            if (offered)
                                QuickOfferBannersDone();
                            coop::notify::Post(msg);
                        } else if (now - q.m_SinceMs >= (q.m_Step == QStep::Accepting ? QuickAcceptMs : QuickTimeoutMs)) {
                            /* De gever houdt het dan (kortere termijn) ; zonder GIVD 1 nooit toevoegen. */
                            Logging.Log("[botw-coop] geven : aanbod %u van J%d verlopen", q.m_Serial, q.m_Peer);
                            std::snprintf(msg, sizeof(msg), Tr("Aanbod van %s verlopen", "Offer from %s expired"), q.m_From);
                            const bool offered = q.m_Step == QStep::Offered;
                            q = Quick {};
                            if (offered)
                                QuickOfferBannersDone();
                            coop::notify::Post(msg);
                        } else if (q.m_Step == QStep::Offered && !q.m_Shown && canTouch) {
                            q.m_Shown = true;
                            QuickDescribe(q, what, sizeof(what));
                            std::snprintf(msg, sizeof(msg), Tr("%s geeft je %s · L+R+A ja · L+R+B nee", "%s gives you %s · L+R+A yes · L+R+B no"),
                                          q.m_From, what);
                            if (Utf8Length(msg) <= 46) {
                                coop::notify::Post(msg, coop::notify::TagGiveOffer);
                            } else {
                                std::snprintf(msg, sizeof(msg), Tr("%s geeft je %s", "%s gives you %s"), q.m_From, what);
                                coop::notify::Post(msg, coop::notify::TagGiveOffer);
                                coop::notify::Post(Tr("Aannemen: L+R+A · weigeren: L+R+B", "Accept: L+R+A · decline: L+R+B"),
                                                   coop::notify::TagGiveOffer);
                            }
                        }
                        break;
                    case QStep::Credit:
                        if (!canTouch || oldWorld || !AddItems(q.m_Item))
                            break;
                        Logging.Log("[botw-coop] geven : %s x%d ontvangen van J%d (aanbod %u)", q.m_Item.m_Name, q.m_Item.m_Count, q.m_Peer, q.m_Serial);
                        QuickDescribe(q, what, sizeof(what));
                        std::snprintf(msg, sizeof(msg), Tr("Ontvangen: %s", "Received: %s"), what);
                        coop::notify::Post(msg);
                        q = Quick {};
                        break;
                }
            }
        }

        /* L+R+Y : met partner meteen geven, anders via het logboek (bewaring). */
        void Give() {
            if (PartnerId() != 0) {
                QuickGive();
                return;
            }
            if (!g_Ledger.load(std::memory_order_acquire)) {
                coop::notify::Post(Tr("Geven kan niet: partner niet verbonden", "Can't give: partner not connected"));
                return;
            }
            LedgerGive();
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
                else if (e->m_Role == Role::Giver && e->m_Step == Step::AwaitIntent) {
                    e->m_Step = Step::Done;
                    Logging.Log("[botw-coop] transfers : intentie %.8s vastgelegd (%s)", id, word);
                }
            } else if (std::sscanf(line, "TXF %39s %47s", id, word) == 2) {
                Entry* e = Find(id);
                if (e == nullptr)
                    return;
                Logging.Log("[botw-coop] transfers : weigering %.8s (%s)", id, word);
                if (e->m_Role == Role::Giver && e->m_Step == Step::AwaitIntent)
                    e->m_Step = Step::Restore;
                else if (e->m_Role == Role::Receiver && e->m_Step == Step::Claiming) {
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
                    char msg[192];
                    char what[128];
                    DescribeItem(what, sizeof(what), Label(e->m_Name), e->m_Count, e->m_Value, e->m_ModFlags, e->m_ModValue, coop::config::g_English);
                    std::snprintf(msg, sizeof(msg), Tr("%s geweigerd · L+R+X terugnemen", "%s declined · L+R+X to take back"), what);
                    coop::notify::Post(msg);
                }
            }
        }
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
        if (std::strncmp(line, "GIVE ", 5) == 0 || std::strncmp(line, "GIVR ", 5) == 0 || std::strncmp(line, "GIVD ", 5) == 0)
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

    std::uint64_t FilterPad(std::uint64_t buttons) {
        /* Actief met logboek of met een partner in de sessie (snel geven). */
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
        const bool canTouch = CanTouchInventory();
        QuickTick(canTouch);
        if (!canTouch)
            return;
#ifdef COOP_REMOTE_PAD
        static int s_GiveSeen = 0;
        const int give = g_TestGive.load(std::memory_order_acquire);
        if (give != s_GiveSeen) {
            s_GiveSeen = give;
            Give();
        }
#endif
        if (action == Previous || action == Next) {
            if (SelectItem(action == Previous ? -1 : 1) == nullptr)
                coop::notify::Post(Tr("Geen voorwerp om aan te bieden", "No item to offer"));
        } else if (action == More || action == Less) {
            ChangeQuantity(action == More ? 1 : -1);
        } else if (action == Offer) {
            Give();
        } else if ((action == Accept || action == Decline) && QuickFirstOffer() != nullptr) {
            QuickAnswer(*QuickFirstOffer(), action == Accept);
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
                char msg[192];
                char what[128];
                DescribeItem(what, sizeof(what), Label(offer->m_Name), offer->m_Count, offer->m_Value, offer->m_ModFlags, offer->m_ModValue, coop::config::g_English);
                std::snprintf(msg, sizeof(msg), Tr("Aanbod: %s · L+R+A ja · L+R+B nee", "Offer: %s · L+R+A yes · L+R+B no"), what);
                coop::notify::Post(msg);
            }
        } else {
            presented[0] = '\0';
        }
        const auto now = coop::clock::NowMs();
        const auto loaded = coop::saves::ReadEvents().m_Loaded;
        for (Entry& e : s_Entries) {
            if (e.m_Step == Step::Restore)
                Restore(e);
            else if (ledger && e.m_Step == Step::Credit)
                Credit(e);
            else if (ledger && now >= e.m_RetryAt && e.m_LoadEpoch == loaded) {
                if (e.m_Step == Step::AwaitIntent && coop::saves::HasMarker('D', e.m_Id)) {
                    SendIntent(e);
                    e.m_RetryAt = now + 1500;
                } else if (e.m_Step == Step::Claiming) {
                    Send("TXC %.32s\n", e.m_Id);
                    e.m_RetryAt = now + 1500;
                }
            }
        }
    }

}
