#include "bombs.hpp"

#include "champion_fx.hpp"
#include "clock.hpp"
#include "game.hpp"
#include "horse_follow.hpp"
#include "leftovers.hpp"
#include "log_budget.hpp"
#include "player_damage.hpp"
#include "player_rows.hpp"
#include "players.hpp"
#include "pops.hpp"
#include "pvp.hpp"
#include "session.hpp"
#include "test_switch.hpp"

#include "lib.hpp"
#include <lib/log/logger_mgr.hpp>

#include <cmath>
#include <cstring>

/* Voir bombs.hpp. */
namespace coop::bombs {

    namespace {
        /* Noms des acteurs (Pack/TitleBG.pack, RomFS 1.9.0). Index = type annonce dans BOMB. */
        constexpr const char* Names[KindCount] = { nullptr, "RemoteBomb", "RemoteBomb2", "RemoteBombCube", "RemoteBombCube2" };

        int SlotOf(std::uint32_t kind) { return kind >= 3 ? 1 : 0; }

        constexpr int           ScanEvery = 3;
        constexpr std::uint64_t StaleFrames = 90;     /* ~3 s sans message BOMB : bombe tenue pour partie (choix) */
        constexpr std::uint64_t RequestTimeout = 600; /* images avant d'abandonner une creation (choix) */
        constexpr float         ShowRadius = 200.0f;  /* au-dela, la bombe du partenaire n'est pas recreee (choix) */

        enum class CopyState { None, Wanted, Requested, Alive, Lost };

        struct Copy {
            std::uint32_t  m_Kind = 0;
            std::uint32_t  m_Serial = 0;
            CopyState      m_State = CopyState::None;
            std::uintptr_t m_Actor = 0;
            std::uint32_t  m_Id = 0;       /* leftovers.hpp */
            int            m_Missing = 0;
            std::uint64_t  m_Since = 0;
            int            m_Failures = 0;
        };

        Copy s_Copies[CopySlots];
        /* Poignees de creation (relecture Codex et Gemini : la copie etait retrouvee par son nom pres du point de
           creation, et pouvait etre confondue avec notre propre bombe). En memoire statique, hors de Copy : le jeu
           ecrit dedans jusqu'a ce que l'acteur soit pret (game.hpp). */
        coop::game::ActorHandle s_Handles[CopySlots];

        State         s_LastRemote[CopySlots];
        std::uint32_t s_RemoteCount[CopySlots] = {};
        std::uint64_t s_RemoteChanged[CopySlots] = {};
        std::uint64_t s_Frames = 0;

        /* Nos bombes : acteur reconnu et numero annonce (change a chaque nouvelle bombe). */
        std::uintptr_t s_Own[Slots] = {};
        std::uint32_t  s_OwnSerial[Slots] = {};
        float          s_OwnMtx[Slots][12] = {};
        bool           s_OwnExploded[Slots] = {};
        /* Releves de suite ou le bit d'explosion est leve (NOTES 6.09). 5 releves = 12 a 15 images. */
        constexpr int  ExplodeConfirmScans = 5;
        int            s_ExplodeScans[Slots] = {};
        /* Derniere bombe du partenaire dont l'explosion a ete montree (une seule fois par bombe). */
        std::uint32_t  s_ShownExplosion[CopySlots] = {};
        coop::log_budget::Budget s_Logs { 80 };

        bool Log() { return s_Logs.Allow(); }

        /* De plek komt 10 keer per seconde binnen : elk beeld een tussenstand, anders rolt en vliegt de kopie in stapjes. */
        coop::horse_follow::Glide s_Glide[CopySlots];
        float s_GlideLast[CopySlots][3] = {};
        std::uint64_t s_GlideMs[CopySlots] = {};

        void PlaceCopy(int s, std::uint64_t now) {
            float at[12], velocity[3] = {};
            s_Glide[s].At(now, at);
            const auto dt = static_cast<float>(now - s_GlideMs[s]);
            for (int i = 0; i < 3; i++) {
                if (dt > 0.0f && dt < 200.0f)
                    velocity[i] = (at[i * 4 + 3] - s_GlideLast[s][i]) * 1000.0f / dt;
                s_GlideLast[s][i] = at[i * 4 + 3];
            }
            s_GlideMs[s] = now;
            const auto actor = s_Copies[s].m_Actor;
            if (coop::game::SetActorBodyTransform(actor, at) != 0)
                coop::game::SetActorMtx(actor, at);
            else
                coop::game::SetActorBodyVelocity(actor, velocity); /* anders telt de zwaartekracht elk beeld op */
        }

        /* Copies dont le retrait est demande (deleteLater) : encore listees quelques images. Sans cette liste,
           la copie retiree etait prise pour notre propre bombe et renvoyee a l'autre, qui la recreait, et ainsi
           de suite (essai bm2 : aller-retour toutes les 3 s apres l'explosion). */
        struct Dying {
            std::uintptr_t m_Actor = 0;
            std::uint64_t  m_Since = 0;
        };
        Dying s_Dying[12];

        void MarkDying(std::uintptr_t actor) {
            Dying* slot = &s_Dying[0];
            for (Dying& d : s_Dying)
                if (d.m_Actor == 0 || d.m_Since < slot->m_Since) {
                    slot = &d;
                    if (d.m_Actor == 0)
                        break;
                }
            slot->m_Actor = actor;
            slot->m_Since = s_Frames;
        }

        /* Copies qui explosent d'elles-memes : retirees en secours si elles sont encore la apres ExplodeFallback images. */
        constexpr std::uint64_t ExplodeFallback = 150;
        /* NOTES 6.22 : copie mise a feu comme par la tablette ; si son explosion (bit 0x20) n'a pas commence apres
           DetonateFallback images, elle explose par changeToExplodeChild (souffle sans sphere, comme avant). */
        constexpr std::uint64_t DetonateFallback = 40;
        struct Exploding {
            std::uintptr_t m_Actor = 0;
            std::uint32_t  m_Id = 0;
            std::uint64_t  m_Since = 0;
            bool           m_Detonated = false; /* en attente de l'explosion chimique du jeu */
            std::uint32_t  m_Blast = 0;         /* blast_rules.hpp */
            bool           m_Hidden = false;    /* bom voor een bompijl */
        };
        Exploding s_Exploding[6];
        int s_DetonateLogs = 0;

        void CheckExplosions() {
            for (Exploding& x : s_Exploding) {
                if (x.m_Actor == 0)
                    continue;
#ifdef COOP_TEST_KIT
                if (x.m_Hidden && coop::game::IsSameActor(x.m_Actor, x.m_Id))
                    coop::game::HideModel(x.m_Actor);
                if (const auto frame = s_Frames - x.m_Since; (frame == 5 || frame == 15) && coop::game::IsSameActor(x.m_Actor, x.m_Id)) {
                    float m[12];
                    coop::game::GetActorMtx(x.m_Actor, m);
                    Logging.Log("[botw-coop] test bom : ontploffing van de partner beeld %lu : vlaggen %08x, plek (%.1f, %.1f, %.1f)", frame,
                        coop::game::RemoteBombFlags(x.m_Actor), static_cast<double>(m[3]), static_cast<double>(m[7]), static_cast<double>(m[11]));
                }
#endif
                if (x.m_Detonated && coop::game::IsSameActor(x.m_Actor, x.m_Id)) {
                    if (coop::game::IsRemoteBombExploding(x.m_Actor)) {
                        x.m_Detonated = false;
                        if (s_DetonateLogs++ < 20)
                            Logging.Log("[botw-coop] bom van de partner : ontsteking overgenomen door het spel na %lu frames (explosie gereserveerd)",
                                s_Frames - x.m_Since);
                    } else if (s_Frames - x.m_Since >= DetonateFallback) {
                        x.m_Detonated = false;
                        const int rc = coop::game::ExplodeRemoteBomb(x.m_Actor);
                        if (s_DetonateLogs++ < 20)
                            Logging.Log("[botw-coop] bom van de partner : ontsteking zonder effect na %lu frames, directe explosie (rc=%d)",
                                DetonateFallback, rc);
                    }
                }
                if (!coop::game::IsSameActor(x.m_Actor, x.m_Id)) {
                    if (Log())
                        Logging.Log("[botw-coop] bom van de partner : onze kopie is verdwenen na %lu frames (explosie klaar)",
                            s_Frames - x.m_Since);
                    x = Exploding {};
                } else if (s_Frames - x.m_Since >= ExplodeFallback) {
                    coop::game::DeleteActor(x.m_Actor);
                    MarkDying(x.m_Actor);
                    if (Log())
                        Logging.Log("[botw-coop] bom van de partner : kopie nog %lu frames aanwezig na zijn explosie, verwijderd", ExplodeFallback);
                    x = Exploding {};
                }
            }
        }

        /* Kopie van de partner aansteken zoals de tablet (NOTES 6.22), of direct als dat geweigerd wordt. 0 : hij gaat af en
           wordt hierboven verder gevolgd. */
        int Ignite(std::uintptr_t actor, bool& detonated, bool hidden = false) {
            int rc = coop::game::DetonateRemoteBomb(actor);
            detonated = rc == 0;
            if (!detonated)
                rc = coop::game::ExplodeRemoteBomb(actor);
            if (rc != 0)
                return rc;
            Exploding* slot = &s_Exploding[0];
            for (Exploding& x : s_Exploding) {
                if (x.m_Actor == 0) {
                    slot = &x;
                    break;
                }
                if (x.m_Since < slot->m_Since)
                    slot = &x;
            }
            if (slot->m_Actor != 0 && coop::game::IsSameActor(slot->m_Actor, slot->m_Id))
                coop::game::DeleteActor(slot->m_Actor);
            *slot = Exploding { actor, coop::game::GetActorId(actor), s_Frames, detonated, 0, hidden };
            MarkDying(actor); /* jamais reprise comme notre bombe */
            return 0;
        }

        /*
         * Alleen in de testbouw gevraagd (PrepareBlasts) : de tweede manier voor de inslag van een bompijl van de partner. Een
         * onzichtbare RemoteBomb ontploft daar echt, met beeld en geluid van de pijl. Ze wachten onder de grond, want maken duurt
         * te lang. Ze horen niet bij s_Copies : ze worden nooit gemeld en hebben geen nummer.
         */
        struct Spare {
            CopyState m_State = CopyState::None;
            std::uintptr_t m_Actor = 0;
            std::uint32_t m_Id = 0;
            int m_Missing = 0;
            std::uint64_t m_Since = 0;
            int m_Step = -1;            /* beelden op de plek van de inslag, -1 : wacht nog */
            float m_At[3] = {};
            std::uintptr_t m_Look = 0;  /* pijl van de partner */
        };
        constexpr int SpareCount = 3;
        constexpr int IgniteStep = 3;   /* eerst even op zijn plek, zoals de bom van de partner die hier al lag */
        constexpr const char* SpareName = Names[1];
        Spare s_Spares[SpareCount];
        coop::game::ActorHandle s_SpareHandles[SpareCount];
        int s_SparesWanted = 0, s_SpareFailures = 0;
        float s_SparePark[3] = {};

        void RemoveSpare(int i) {
            Spare& b = s_Spares[i];
            if (b.m_State == CopyState::Requested)
                coop::game::CancelActorRequest(s_SpareHandles[i]);
            else if (b.m_State == CopyState::Alive) {
                if (coop::leftovers::Check(b.m_Actor, b.m_Id, b.m_Missing, SpareName) == coop::leftovers::Seen::Here) {
                    coop::game::DeleteActor(b.m_Actor);
                    MarkDying(b.m_Actor);
                } else
                    coop::leftovers::Add(b.m_Actor, b.m_Id, SpareName);
            }
            b = Spare {};
        }

        void HoldSpare(const Spare& b, const float (&at)[3]) {
            constexpr float Still[3] = {};
            const float m[12] = { 1, 0, 0, at[0], 0, 1, 0, at[1], 0, 0, 1, at[2] };
            if (coop::game::SetActorBodyTransform(b.m_Actor, m) != 0)
                coop::game::SetActorMtx(b.m_Actor, m);
            else
                coop::game::SetActorBodyVelocity(b.m_Actor, Still);
        }

        void UpdateSpares() {
            if (s_SparesWanted == 0)
                s_SpareFailures = 0;
            int waiting = 0, empty = -1;
            for (int i = 0; i < SpareCount; i++) {
                Spare& b = s_Spares[i];
                if (b.m_State == CopyState::None) {
                    empty = i;
                    continue;
                }
                if (b.m_Step < 0 && s_SparesWanted == 0) {
                    RemoveSpare(i);
                    continue;
                }
                waiting += b.m_Step < 0;
                if (b.m_State == CopyState::Requested) {
                    const int status = coop::game::GetHandleStatus(s_SpareHandles[i]);
                    const std::uintptr_t actor = status == 2 ? coop::game::ReleaseAndWakeActor(s_SpareHandles[i]) : 0;
                    if (actor != 0) {
                        coop::leftovers::Forget(actor);
                        b.m_Actor = actor;
                        b.m_State = CopyState::Alive;
                        s_SpareFailures = 0;
                        if (Log())
                            Logging.Log("[botw-coop] bom voor een bompijl van de partner : GEMAAKT na %lu frames", s_Frames - b.m_Since);
                    } else if (const bool failed = s_SpareHandles[i].m_Failed || status == 3 || status == 5; failed || s_Frames - b.m_Since > RequestTimeout) {
                        RemoveSpare(i);
                        s_SpareFailures += failed; /* alleen traag : gewoon opnieuw vragen */
                        if (Log())
                            Logging.Log("[botw-coop] bom voor een bompijl van de partner : aanmaken mislukt (status %d, %d/3)", status, s_SpareFailures);
                    }
                    continue;
                }
                const auto seen = coop::leftovers::Check(b.m_Actor, b.m_Id, b.m_Missing, SpareName);
                if (seen == coop::leftovers::Seen::Gone)
                    RemoveSpare(i);
                if (seen != coop::leftovers::Seen::Here)
                    continue;
                coop::game::DisableActorAttention(b.m_Actor); /* niet op te pakken, zie BlockGrab */
                coop::game::HideModel(b.m_Actor);
                if (b.m_Step < 0) {
                    HoldSpare(b, { s_SparePark[0] + 1.5f * static_cast<float>(i), s_SparePark[1], s_SparePark[2] });
                    continue;
                }
                if (b.m_Step++ < IgniteStep) {
                    HoldSpare(b, b.m_At);
                    continue;
                }
                bool detonated = false;
#ifdef COOP_TEST_KIT
                coop::champion_fx::RedirectExplosion(b.m_Actor, b.m_Look);
#endif
                const int rc = Ignite(b.m_Actor, detonated, true);
                if (Log())
                    Logging.Log("[botw-coop] bompijl van de partner : ontploft op (%.1f, %.1f, %.1f), %s (rc=%d)", static_cast<double>(b.m_At[0]),
                        static_cast<double>(b.m_At[1]), static_cast<double>(b.m_At[2]), rc != 0 ? "niet te zien" : detonated ? "bom aangestoken" : "bom direct ontploft", rc);
                if (rc != 0)
                    RemoveSpare(i);
                else
                    b = Spare {};   /* ontploft nu, CheckExplosions volgt hem */
            }
            if (waiting >= s_SparesWanted || empty < 0 || s_SpareFailures >= 3)
                return;
            Spare& b = s_Spares[empty];
            s_SpareHandles[empty] = coop::game::ActorHandle {};
            if (coop::game::RequestCreateActor(SpareName, s_SparePark, s_SpareHandles[empty])) {
                b.m_State = CopyState::Requested;
                b.m_Since = s_Frames;
            } else
                s_SpareFailures++;
        }

        /* Kopie : de enige interactie van een RemoteBomb is Grab (AttClientList SimpleCarriable). Zonder pakt Link hem niet
           op. Elk beeld, want het spel maakt de interacties soms pas na het wakker worden. */
        void BlockGrab(int s) {
            const int n = coop::game::DisableActorAttention(s_Copies[s].m_Actor);
            if (n > 0 && Log())
                Logging.Log("[botw-coop] bom van de partner : %s nr.%u kan hier niet worden opgepakt (%d interactie(s) weg)",
                    Names[s_Copies[s].m_Kind], s_Copies[s].m_Serial, n);
            static int s_Refused = 0;
            if (n < 0 && s_Frames - s_Copies[s].m_Since > 60 && s_Refused++ == 0)
                Logging.Log("[botw-coop] bom van de partner : oppakken niet geblokkeerd (code %d)", n);
        }

        /* Bereik van de klap : bol van 6 m (AtkExplode, RemoteBomb.bphysics), met ruimte voor beweging. */
        constexpr float ChainRadius = 10.0f;
        std::uint32_t s_ShieldHits[coop::game::ShieldedBombs] = {};

        /* Eerst de kopieen, altijd beschermd. Daarna onze bommen, alleen zolang er vlakbij een kopie
           ontploft ; een straal of antiek wapen in onze wereld werkt verder zoals altijd. */
        void UpdateShields() {
            static_assert(coop::game::ShieldedBombs == CopySlots + Slots);
            std::uintptr_t shielded[coop::game::ShieldedBombs] = {};
            for (int s = 0; s < CopySlots; s++)
                shielded[s] = s_Copies[s].m_Actor;
            for (int s = 0; s < Slots; s++) {
                if (s_Own[s] == 0 || !coop::game::IsActorListed(s_Own[s]))
                    continue;
                float own[3];
                coop::game::GetActorPos(s_Own[s], own);
                for (const Exploding& x : s_Exploding) {
                    if (x.m_Actor == 0 || !coop::game::IsActorListed(x.m_Actor))
                        continue;
                    float at[3];
                    coop::game::GetActorPos(x.m_Actor, at);
                    const float dx = at[0] - own[0], dy = at[1] - own[1], dz = at[2] - own[2];
                    if (dx * dx + dy * dy + dz * dz <= ChainRadius * ChainRadius)
                        shielded[CopySlots + s] = s_Own[s];
                }
            }
            coop::game::SetShieldedBombs(shielded);
            for (int i = 0; i < coop::game::ShieldedBombs; i++) {
                const std::uint32_t hits = coop::game::ShieldedBombHits(i);
                /* Een klap duurt meerdere beelden : alleen het eerste beeld melden. */
                static std::uint64_t s_LastHit[coop::game::ShieldedBombs] = {};
                if (hits == s_ShieldHits[i])
                    continue;
                if ((s_LastHit[i] == 0 || s_Frames - s_LastHit[i] > 30) && Log())
                    Logging.Log("[botw-coop] bom : treffer op %s genegeerd, %s", i < CopySlots ? "de kopie van de partner" : "onze eigen bom",
                        i < CopySlots ? "alleen de eigenaar laat hem ontploffen" : "de ontploffing kwam van de bom van de partner");
                s_LastHit[i] = s_Frames;
                s_ShieldHits[i] = hits;
            }
        }

        /* Welke bommen nu ontploffen, voor de stoot op voorwerpen in Stasis en het leven van vijanden. */
        std::uint32_t s_NextBlast = 1;
        std::uint32_t s_OwnBlast[Slots] = {};

        void PublishBlasts() {
            static_assert(sizeof(s_Exploding) / sizeof(s_Exploding[0]) + Slots <= coop::blast_rules::Max);
            static bool s_Published = false;
            coop::blast_rules::List list;
            int n = 0;
            const auto add = [&](std::uintptr_t actor, std::uint32_t& id, bool partner) {
                if (id == 0 && (id = s_NextBlast++) == 0)
                    id = s_NextBlast++;
                auto& b = list.m_Items[n++];
                b.m_Id = id;
                b.m_Partner = partner;
                coop::game::GetActorPos(actor, b.m_Pos);
            };
            for (Exploding& x : s_Exploding)
                if (x.m_Actor != 0 && coop::game::IsSameActor(x.m_Actor, x.m_Id))
                    add(x.m_Actor, x.m_Blast, true);
            for (int s = 0; s < Slots; s++)
                if (s_Own[s] != 0 && coop::game::IsActorListed(s_Own[s]) && coop::game::IsRemoteBombExploding(s_Own[s]))
                    add(s_Own[s], s_OwnBlast[s], false);
                else
                    s_OwnBlast[s] = 0;
            if (n != 0 || s_Published)
                g_Blasts.Store(list);
            s_Published = n != 0;
        }

        void PruneDying() {
            for (Dying& d : s_Dying)
                if (d.m_Actor != 0 && (s_Frames - d.m_Since > 300 || !coop::game::IsActorListed(d.m_Actor)))
                    d = Dying {};
        }

        std::uint32_t KindOf(const char* name) {
            for (std::uint32_t k = 1; k < KindCount; k++)
                if (std::strcmp(name, Names[k]) == 0)
                    return k;
            return 0;
        }

        bool IsCopyActor(std::uintptr_t actor) {
            if (coop::leftovers::Has(actor))
                return true;
            for (const Dying& d : s_Dying)
                if (d.m_Actor != 0 && d.m_Actor == actor)
                    return true;
            for (const Copy& c : s_Copies)
                if (c.m_Actor != 0 && c.m_Actor == actor)
                    return true;
            for (const Spare& b : s_Spares)
                if (b.m_Actor != 0 && b.m_Actor == actor)
                    return true;
            for (const Exploding& x : s_Exploding)
                if (x.m_Actor != 0 && x.m_Actor == actor)
                    return true;
            return false;
        }

        /* Kopieen (ook ontploffend of bijna weg) voor player_damage.cpp. */
        void PublishPartnerBombs() {
            using coop::player_damage::g_PartnerBombs, coop::player_damage::MaxPartnerBombs;
            static_assert(sizeof(s_Copies) / sizeof(s_Copies[0]) + sizeof(s_Exploding) / sizeof(s_Exploding[0])
                          + sizeof(s_Dying) / sizeof(s_Dying[0]) + SpareCount <= MaxPartnerBombs);
            int n = 0;
            for (const Copy& c : s_Copies)
                g_PartnerBombs[n++].store(c.m_Actor, std::memory_order_relaxed);
            for (const Exploding& x : s_Exploding)
                g_PartnerBombs[n++].store(x.m_Actor, std::memory_order_relaxed);
            for (const Dying& d : s_Dying)
                g_PartnerBombs[n++].store(d.m_Actor, std::memory_order_relaxed);
            for (const Spare& b : s_Spares)
                g_PartnerBombs[n++].store(b.m_Actor, std::memory_order_relaxed);
        }

        struct ScanResult {
            std::uintptr_t m_Actor[Slots] = {};
            std::uint32_t  m_Kind[Slots] = {};
            bool           m_Known[Slots] = {}; /* acteur deja reconnu comme le notre au releve precedent */
        };

        bool ScanOne(const coop::game::ActorInfo& info, void* user) {
            if (info.m_Name == nullptr || std::strncmp(info.m_Name, "RemoteBomb", 10) != 0)
                return false;
            const std::uint32_t kind = KindOf(info.m_Name);
            if (kind == 0 || IsCopyActor(info.m_Actor))
                return false;
            const int s = SlotOf(kind);
            /* Creation d'une copie en cours dans cet emplacement : un acteur nouveau peut etre cette copie, pas encore
               rendue par sa poignee. On attend la fin de la creation pour le classer (relecture Codex). Une bombe deja
               reconnue comme la notre le reste. */
            const bool known = info.m_Actor == s_Own[s];
            for (int r = 0; r < coop::players::Max; r++)
                if (!known && s_Copies[r * Slots + s].m_State == CopyState::Requested)
                    return false;
            if (!known && s == 0)
                for (const Spare& b : s_Spares)
                    if (b.m_State == CopyState::Requested)
                        return false;
            auto* r = static_cast<ScanResult*>(user);
            if (r->m_Actor[s] != 0 && (r->m_Known[s] || !known))
                return false;
            r->m_Actor[s] = info.m_Actor;
            r->m_Kind[s] = kind;
            r->m_Known[s] = known;
            return false;
        }

#ifdef COOP_TEST_BOMB_WATCH
        /* Essai (NOTES 6.05) : tant qu'une de nos bombes existe, journalise chaque acteur nouveau a moins de 40 m d'elle
           (nom, distance, image), pour voir ce que le jeu cree quand elle explose. */
        struct WatchCtx {
            float m_At[3];
        };
        std::uintptr_t s_Seen[512];
        int            s_SeenN = 0;
        int            s_WatchLogs = 0;

        bool WatchOne(const coop::game::ActorInfo& info, void* user) {
            const auto* w = static_cast<const WatchCtx*>(user);
            const float dx = info.m_Pos[0] - w->m_At[0], dy = info.m_Pos[1] - w->m_At[1], dz = info.m_Pos[2] - w->m_At[2];
            const float d2 = dx * dx + dy * dy + dz * dz;
            if (d2 > 40.0f * 40.0f || info.m_Name == nullptr)
                return false;
            for (int i = 0; i < s_SeenN; i++)
                if (s_Seen[i] == info.m_Actor)
                    return false;
            if (s_SeenN < 512)
                s_Seen[s_SeenN++] = info.m_Actor;
            if (s_WatchLogs++ < 400)
                Logging.Log("[botw-coop] test bom : nieuwe acteur %s op %.1f m van onze bom (frame %lu)", info.m_Name,
                    static_cast<double>(std::sqrt(d2)), s_Frames);
            return false;
        }

        void Watch() {
            static float s_Last[3] = {};
            static int s_After = 0;
            std::uintptr_t own = s_Own[0];
            if (own != 0) {
                coop::game::GetActorPos(own, s_Last);
                s_After = 120; /* et 4 s apres sa disparition */
            } else if (s_After > 0) {
                s_After--;
            } else {
                s_SeenN = 0;
                return;
            }
            WatchCtx w;
            std::memcpy(w.m_At, s_Last, sizeof(w.m_At));
            coop::game::ForEachListedActor(WatchOne, &w);
        }
#endif

        /* Onze bom ontploft bij de partner (bv. bij zijn benen) : de kopie in zijn wereld doet de schade en hij stuurt
           zijn eigen reactie, maar die komt pas na het netwerk. Zoals bij een zwaard- of pijltreffer speelt de pop de
           klap hier meteen (pvp.cpp) ; de late reactie van de partner wordt dan niet nog eens gespeeld. */
        constexpr float BlastRadius = 4.0f, BlastHeavy = 2.5f;
        void PredictBlastOn(int id, const float bomb[3]) {
            float feet[3];
            if (!coop::pops::PosOf(id, feet))
                return;
            const float dx = feet[0] - bomb[0], dy = feet[1] + 0.8f - bomb[1], dz = feet[2] - bomb[2];
            const float d = std::sqrt(dx * dx + dy * dy + dz * dz);
            if (d > BlastRadius)
                return;
            coop::pops::Hit(id, d <= BlastHeavy ? 2 : 1, bomb, 3500); /* zijn eigen schade-code kan pas na de ontploffing komen */
            if (Log())
                Logging.Log("[botw-coop] bom : ontploft op %.1f m van J%d, pop reageert (%s)", static_cast<double>(d), id,
                    d <= BlastHeavy ? "neer" : "middel");
        }

        void PredictBlast(const float* mtx) {
            if (!coop::pvp::g_FriendlyFire.load(std::memory_order_relaxed))
                return;
            const float bomb[3] = { mtx[3], mtx[7], mtx[11] };
            const int mate = coop::session::g_Remote.Id();
            PredictBlastOn(mate, bomb);
            coop::players::Info info;
            for (int i = 0; coop::players::Many() && i < coop::players::Max; i++)
                if (coop::players::g_Table.At(i, info) && info.m_Id != mate)
                    PredictBlastOn(info.m_Id, bomb);
        }

        void ScanLocal(std::uint64_t stageRevision) {
            ScanResult r;
            coop::game::ForEachNamedActor([](const char* name) { return std::strncmp(name, "RemoteBomb", 10) == 0; }, ScanOne, &r);
            for (int s = 0; s < Slots; s++) {
#ifdef COOP_TEST_BOMB_TRACE
                {
                    static std::uint32_t s_LastFlags[Slots] = {};
                    static int s_TraceLogs = 0;
                    const std::uint32_t flags = r.m_Actor[s] != 0 ? coop::game::RemoteBombFlags(r.m_Actor[s]) : 0;
                    if (flags != s_LastFlags[s] && s_TraceLogs++ < 200)
                        Logging.Log("[botw-coop] test bom : acteur %lx woord+0x518 %08x -> %08x (frame %lu)", r.m_Actor[s],
                            s_LastFlags[s], flags, s_Frames);
                    s_LastFlags[s] = flags;
                }
#endif
                if (r.m_Actor[s] != s_Own[s]) {
                    if (r.m_Actor[s] != 0)
                        s_OwnSerial[s]++;
                    /* Disparue pendant que le monde est charge (ScanLocal ne tourne qu'alors) : explosion. */
                    s_OwnExploded[s] = r.m_Actor[s] == 0 && s_Own[s] != 0;
                    s_ExplodeScans[s] = 0;
                    if (Log())
                        Logging.Log("[botw-coop] bom : onze %s %s (nr.%u)", s == 0 ? "ronde bom" : "kubusbom",
                            r.m_Actor[s] != 0 ? Names[r.m_Kind[s]] : "a disparu (explosee)", s_OwnSerial[s]);
                }
                s_Own[s] = r.m_Actor[s];
                State st;
                st.m_Scope.m_StageRevision = stageRevision;
                st.m_Kind = r.m_Kind[s];
                st.m_Serial = s_OwnSerial[s];
                if (r.m_Actor[s] != 0) {
                    coop::game::GetActorMtx(r.m_Actor[s], st.m_Mtx);
                    std::memcpy(s_OwnMtx[s], st.m_Mtx, sizeof(st.m_Mtx));
                    /* Explosion commencee (NOTES 6.05) : annoncee sans attendre la disparition de la bombe, qui n'arrive
                       qu'a la fin de sa sequence (~51 images, pres de 4 s a 13 images/s : l'autre explosait trop tard).
                       NOTES 6.09 (essai bt1) : le bit se leve aussi ~6 images quand Link sort la bombe ; la vraie
                       explosion le garde ~100 images. Il doit tenir ExplodeConfirmScans releves de suite. */
                    if (coop::game::IsRemoteBombExploding(r.m_Actor[s]))
                        s_ExplodeScans[s]++;
                    else
                        s_ExplodeScans[s] = 0;
                    if (s_ExplodeScans[s] >= ExplodeConfirmScans) {
                        st.m_Exploded = 1;
                        if (!s_OwnExploded[s] && Log())
                            Logging.Log("[botw-coop] bom : onze %s nr.%u begint te exploderen op (%.2f, %.2f, %.2f)", Names[r.m_Kind[s]], s_OwnSerial[s],
                                static_cast<double>(st.m_Mtx[3]), static_cast<double>(st.m_Mtx[7]), static_cast<double>(st.m_Mtx[11]));
                        if (!s_OwnExploded[s])
                            PredictBlast(st.m_Mtx);
                        s_OwnExploded[s] = true;
                    }
                } else if (s_OwnExploded[s]) {
                    st.m_Exploded = 1;
                    std::memcpy(st.m_Mtx, s_OwnMtx[s], sizeof(st.m_Mtx));
                }
                g_Local[s].Store(st);
            }
        }

        void RemoveCopy(Copy& c, const char* why) {
            if (c.m_Actor == 0)
                return;
            if (coop::leftovers::Check(c.m_Actor, c.m_Id, c.m_Missing, Names[c.m_Kind]) == coop::leftovers::Seen::Here) {
                coop::game::DeleteActor(c.m_Actor);
                MarkDying(c.m_Actor);
                if (Log())
                    Logging.Log("[botw-coop] bom van de partner : %s verwijderd (%s)", Names[c.m_Kind], why);
            } else
                coop::leftovers::Add(c.m_Actor, c.m_Id, Names[c.m_Kind]);
            c.m_Actor = 0;
        }

        void ApplyRemote(int s, const float player[3], const coop::session::SpatialScope& peerStage) {
            Copy& c = s_Copies[s];
            State want = s_LastRemote[s];
            if (State fresh; g_Remote[s].TryLoad(fresh))
                want = s_LastRemote[s] = fresh;
            const std::uint32_t count = g_Remote[s].Count();
            if (count != s_RemoteCount[s]) {
                s_RemoteCount[s] = count;
                s_RemoteChanged[s] = s_Frames;
                if (want.m_Kind != 0 && want.m_Serial == c.m_Serial)
                    s_Glide[s].Push(want.m_Mtx, coop::clock::NowMs());
            }
            const bool wrongStage = !want.m_Scope.Matches(peerStage);
            const bool stale = wrongStage || s_Frames - s_RemoteChanged[s] > StaleFrames;
            if (wrongStage && c.m_State == CopyState::Requested) {
                coop::game::CancelActorRequest(s_Handles[s]);
                c = Copy {};
            }
            if (stale || want.m_Kind >= KindCount)
                want.m_Kind = 0;
            /* Explosion annoncee de la bombe qu'on montrait (meme numero) : l'acteur Explode a sa derniere place,
               une seule fois par bombe, si elle est assez pres de nous. */
            /* Aussi pendant la creation de la copie : sinon l'explosion etait perdue (relecture Codex). */
            /* Zo ook een kopie die even niet in de lijst staat (m_Missing). */
            /* Copie encore en creation : l'explosion attend qu'elle soit prete (l'emetteur la renvoie 10 fois par seconde
               tant que sa bombe existe ; relecture Codex : elle etait marquee montree sans l'etre). */
            if (!stale && want.m_Exploded != 0 && c.m_Kind != 0 && want.m_Serial == c.m_Serial && want.m_Serial != s_ShownExplosion[s]
                && c.m_State != CopyState::Requested && c.m_Missing == 0) {
                s_ShownExplosion[s] = want.m_Serial;
                const float at[3] = { want.m_Mtx[3], want.m_Mtx[7], want.m_Mtx[11] };
                const float dx = at[0] - player[0], dy = at[1] - player[1], dz = at[2] - player[2];
                if (dx * dx + dy * dy + dz * dz <= ShowRadius * ShowRadius) {
                    /* NOTES 6.02/6.03 : ni l'acteur Explode, ni la sequence Bomb_Explode, ni le seul changement d'enfant de
                       l'IA ne se voient. NOTES 6.04 : la copie explose par la fonction du jeu elle-meme
                       (RemoteBomb::changeToExplodeChild, game::ExplodeRemoteBomb), a la derniere place de la vraie. Elle se
                       supprime seule ; on ne la retire qu'en secours, ExplodeFallback images plus tard. */
                    int rc = -100;
                    bool detonated = false;
                    if (c.m_State == CopyState::Alive && c.m_Actor != 0 && coop::game::IsActorListed(c.m_Actor)) {
                        if (coop::game::SetActorBodyTransform(c.m_Actor, want.m_Mtx) != 0)
                            coop::game::SetActorMtx(c.m_Actor, want.m_Mtx);
                        /* NOTES 6.22 : mise a feu comme par la tablette (la chimie du jeu fait l'explosion et sa sphere) ;
                           explosion directe si la mise a feu est refusee, ou plus tard en secours (CheckExplosions). */
                        rc = Ignite(c.m_Actor, detonated);
                        if (rc == 0) {
                            c.m_Actor = 0;        /* RemoveCopy ne la retire pas : elle explose */
                            c.m_State = CopyState::Lost; /* plus suivie ni recreee pour ce numero */
                        }
                    }
                    if (Log())
                        Logging.Log("[botw-coop] bom van de partner : %s nr.%u ontploft op (%.1f, %.1f, %.1f), %s (rc=%d)", Names[c.m_Kind],
                            want.m_Serial, static_cast<double>(at[0]), static_cast<double>(at[1]), static_cast<double>(at[2]),
                            rc != 0 ? "explosion non montree" : detonated ? "onze kopie aangestoken" : "onze kopie ontploft", rc);
                }
            }
            if (want.m_Kind == 0)
                want.m_Serial = 0;

            if (c.m_State == CopyState::Requested) {
                /* Creation en cours : on la finit d'abord (sinon l'acteur cree resterait orphelin). */
                const int status = coop::game::GetHandleStatus(s_Handles[s]);
                const std::uintptr_t actor = status == 2 ? coop::game::ReleaseAndWakeActor(s_Handles[s]) : 0;
                if (actor != 0) {
                    coop::leftovers::Forget(actor);
                    c.m_Actor = actor;
                    c.m_Id = 0;
                    c.m_Missing = 0;
                    c.m_State = CopyState::Alive;
                    s_Glide[s].Reset(want.m_Mtx);
                    BlockGrab(s);
                    if (Log())
                        Logging.Log("[botw-coop] bom van de partner : %s nr.%u GEMAAKT na %lu frames", Names[c.m_Kind], c.m_Serial,
                            s_Frames - c.m_Since);
                } else if (s_Handles[s].m_Failed || status == 3 || status == 5 || s_Frames - c.m_Since > RequestTimeout) {
                    coop::game::CancelActorRequest(s_Handles[s]); /* anders kan er later nog een losse bom verschijnen */
                    c.m_Failures++;
                    c.m_State = c.m_Failures >= 3 ? CopyState::Lost : CopyState::Wanted;
                    if (Log())
                        Logging.Log("[botw-coop] bom van de partner : aanmaken van %s mislukt (status %d, mislukking %d/3)", Names[c.m_Kind], status,
                            c.m_Failures);
                } else {
                    return;
                }
            }

            /* Autre bombe chez le partenaire (type ou numero different) : la copie actuelle part, la nouvelle vient. */
            if (want.m_Kind != c.m_Kind || want.m_Serial != c.m_Serial) {
                RemoveCopy(c, want.m_Kind == 0 ? "ontploft, opgeborgen of niets meer gehoord" : "andere bom");
                c = Copy {};
                c.m_Kind = want.m_Kind;
                c.m_Serial = want.m_Serial;
                c.m_State = want.m_Kind != 0 ? CopyState::Wanted : CopyState::None;
                /* Nouvelle bombe : son explosion pourra etre montree, meme si son numero a deja servi (partenaire qui a
                   relance son jeu et recompte depuis 1 ; relecture Codex). */
                if (want.m_Kind != 0)
                    s_ShownExplosion[s] = 0;
            }

            switch (c.m_State) {
                case CopyState::None:
                case CopyState::Lost:
                case CopyState::Requested:
                    break;

                case CopyState::Wanted: {
                    const float pos[3] = { want.m_Mtx[3], want.m_Mtx[7], want.m_Mtx[11] };
                    const float dx = pos[0] - player[0], dy = pos[1] - player[1], dz = pos[2] - player[2];
                    if (dx * dx + dy * dy + dz * dz > ShowRadius * ShowRadius)
                        break;
                    s_Handles[s] = coop::game::ActorHandle {};
                    if (coop::game::RequestCreateActor(Names[c.m_Kind], pos, s_Handles[s])) {
                        c.m_State = CopyState::Requested;
                        c.m_Since = s_Frames;
                    } else {
                        c.m_State = CopyState::Lost;
                        if (Log())
                            Logging.Log("[botw-coop] bom van de partner : het spel weigert \"%s\" aan te maken", Names[c.m_Kind]);
                    }
                    break;
                }

                case CopyState::Alive: {
                    const auto seen = coop::leftovers::Check(c.m_Actor, c.m_Id, c.m_Missing, Names[c.m_Kind]);
                    if (seen == coop::leftovers::Seen::Wait)
                        break;
                    if (seen == coop::leftovers::Seen::Gone) {
                        coop::leftovers::Add(c.m_Actor, c.m_Id, Names[c.m_Kind]);
                        /* Detruite chez nous (prise dans une explosion...) : pas recreee avant la prochaine bombe du
                           partenaire (numero suivant). */
                        if (Log())
                            Logging.Log("[botw-coop] bom van de partner : %s nr.%u vernietigd door het spel, niet opnieuw gemaakt", Names[c.m_Kind], c.m_Serial);
                        c.m_Actor = 0;
                        c.m_Missing = 0;
                        c.m_State = CopyState::Lost;
                        break;
                    }
                    BlockGrab(s);
                    PlaceCopy(s, coop::clock::NowMs());
                    break;
                }
            }
        }
    }

#ifdef COOP_TEST_KIT
    void PrepareBlasts(int count, const float (&park)[3]) {
        s_SparesWanted = count;
        std::memcpy(s_SparePark, park, sizeof(s_SparePark));
    }

    bool StartBlast(const float (&at)[3], std::uintptr_t look) {
        for (Spare& b : s_Spares)
            if (b.m_State == CopyState::Alive && b.m_Step < 0 && b.m_Missing == 0) {
                std::memcpy(b.m_At, at, sizeof(b.m_At));
                b.m_Look = look;
                b.m_Step = 0;
                return true;
            }
        return false;
    }
#endif

#ifdef COOP_TEST_KIT
    namespace {
        /* Proef : een echte vierkante bom van onszelf, zonder het runemenu, 6 m voor Link (die blijft dan buiten de knal). ScanOne
           herkent hem als onze eigen bom, dus alles daarna (melden, schade bij de anderen) loopt zoals in het spel. Een ronde bom
           rolde van de helling weg voordat hij ontplofte. */
        void RunTestCommand(const coop::game::PlayerState& st) {
            static coop::game::ActorHandle s_Handle;
            static std::uintptr_t s_Bomb = 0;
            static int s_Settle = 0;
            const int command = coop::test_switch::g_Command.exchange(coop::test_switch::Nothing, std::memory_order_acq_rel);
            if (command == coop::test_switch::MakeBomb && s_Handle.m_Unit == 0) {
                float m[12];
                coop::game::GetActorMtx(st.m_PlayerActor, m);
                const float at[3] = { m[3] + m[2] * 6.0f, m[7] + 1.0f, m[11] + m[10] * 6.0f };
                s_Bomb = 0;
                const bool ok = coop::game::RequestCreateActor("RemoteBombCube", at, s_Handle);
                Logging.Log("[botw-coop] test : vierkante bom %s op (%.2f, %.2f, %.2f)", ok ? "gevraagd" : "GEWEIGERD", static_cast<double>(at[0]),
                    static_cast<double>(at[1]), static_cast<double>(at[2]));
            }
            if (s_Handle.m_Unit != 0)
                if (const int status = coop::game::GetHandleStatus(s_Handle); s_Handle.m_Failed || status == 2 || status == 3 || status == 5) {
                    s_Bomb = status == 2 ? coop::game::ReleaseAndWakeActor(s_Handle) : 0;
                    s_Handle = coop::game::ActorHandle {};
                    if (s_Bomb != 0)
                        coop::leftovers::Forget(s_Bomb);
                    Logging.Log("[botw-coop] test : vierkante bom %s", s_Bomb != 0 ? "gemaakt" : "niet gemaakt");
                    s_Settle = s_Bomb != 0 ? 40 : 0;
                }
            /* Na het vallen de echte plek melden : daar zet het proefscript de spelers omheen. */
            if (s_Settle > 0 && --s_Settle == 0 && coop::game::IsActorListed(s_Bomb)) {
                float m[12];
                coop::game::GetActorMtx(s_Bomb, m);
                Logging.Log("[botw-coop] test : vierkante bom ligt op (%.2f, %.2f, %.2f)", static_cast<double>(m[3]), static_cast<double>(m[7]),
                    static_cast<double>(m[11]));
            }
            if (command == coop::test_switch::BlowBomb) {
                const int rc = s_Bomb != 0 && coop::game::IsActorListed(s_Bomb) ? coop::game::DetonateRemoteBomb(s_Bomb) : -50;
                Logging.Log("[botw-coop] test : vierkante bom ontsteken (rc=%d)", rc);
            }
            if (command == coop::test_switch::EquipBombArrow) {
                int before = 0, after = 0;
                bool ok = coop::game::EquipArrow("BombArrow_A");
                if (!ok)
                    ok = coop::game::AddInventoryItem("BombArrow_A", 10, before, after) && coop::game::EquipArrow("BombArrow_A");
                Logging.Log("[botw-coop] test : bompijl %s", ok ? "uitgerust" : "NIET uitgerust");
            }
        }
    }
#endif

    const char* KindName(std::uint32_t kind) { return kind < KindCount ? Names[kind] : nullptr; }

    void OnFrame() {
        s_Frames++;
        const auto stage = coop::game::ReadLoadedStage();
        if (stage.m_Revision == 0) {
            for (Exploding& x : s_Exploding)
                x = Exploding {}; /* disparues avec le monde */
            for (Spare& b : s_Spares)
                if (b.m_State == CopyState::Alive)
                    b = Spare {};
            /* Chargement : les acteurs disparaissent avec le monde. Une creation en cours n'est pas abandonnee ici
               (sa poignee est encore attendue) ; elle finit ou echoue a la sortie du chargement. */
            for (Copy& c : s_Copies)
                if (c.m_State != CopyState::Requested && c.m_State != CopyState::None) {
                    if (Log())
                        Logging.Log("[botw-coop] bom van de partner : %s vergeten (laden)", Names[c.m_Kind]);
                    c = Copy {};
                }
            for (int s = 0; s < Slots; s++) {
                s_Own[s] = 0;
                s_OwnExploded[s] = false; /* disparue avec le chargement : pas une explosion */
                State st;
                st.m_Serial = s_OwnSerial[s];
                g_Local[s].Store(st);
            }
            coop::game::SetShieldedBombs({}); /* adressen van de vorige wereld */
            g_Blasts.Store({});
            return;
        }
        coop::game::PlayerState st;
        if (!coop::game::ReadPlayer(st) || st.m_PlayerActor == 0)
            return;
        CheckExplosions();
        UpdateSpares();
        PruneDying();
#ifdef COOP_TEST_KIT
        RunTestCommand(st);
#endif
        if (s_Frames % ScanEvery == 0)
            ScanLocal(stage.m_Revision);
#ifdef COOP_TEST_BOMB_WATCH
        Watch();
#endif
#ifdef COOP_TEST_BOMB_SELF
        {
            /* Essai (NOTES 6.05) : une bombe creee par le mod chez ce seul joueur, 4 m devant lui, puis explosee par la
               fonction du jeu (changeToExplodeChild) : se voit-elle ? Sans reseau ni copie. */
            static coop::game::ActorHandle s_SelfHandle;
            static std::uintptr_t s_Self = 0;
            static int s_Step = 0;
            static float s_Hold[12] = {};
            static bool s_Holding = false;
            const int step = g_TestStep.load(std::memory_order_acquire);
            const bool create = step != s_Step && (step % 2) == 1;
            const bool explode = step != s_Step && (step % 2) == 0 && step > 0;
            s_Step = step;
            if (create) {
                s_Self = 0;
                s_SelfHandle = coop::game::ActorHandle {};
                float m[12];
                coop::game::GetActorMtx(st.m_PlayerActor, m);
                const float at[3] = { m[3] + m[2] * 4.0f, m[7] + 1.5f, m[11] + m[10] * 4.0f };
                const bool ok = coop::game::RequestCreateActor("RemoteBomb", at, s_SelfHandle);
                Logging.Log("[botw-coop] test losse bom : aanmaken %s op (%.1f, %.1f, %.1f)", ok ? "gevraagd" : "GEWEIGERD",
                    static_cast<double>(at[0]), static_cast<double>(at[1]), static_cast<double>(at[2]));
            } else if (s_Self == 0 && s_SelfHandle.m_Unit != 0 && coop::game::GetHandleStatus(s_SelfHandle) == 2) {
                s_Self = coop::game::ReleaseAndWakeActor(s_SelfHandle);
                MarkDying(s_Self); /* pas annoncee comme notre bombe */
                if (s_Self != 0) {
                    coop::game::GetActorMtx(s_Self, s_Hold);
                    s_Holding = true;
                }
                Logging.Log("[botw-coop] test losse bom : gemaakt (acteur %lx)", s_Self);
            }
            /* Tenue en place jusqu'a l'explosion (sinon elle roule hors de la plateforme, essai bs2). */
            if (s_Holding && s_Self != 0 && coop::game::IsActorListed(s_Self) && !explode) {
                if (coop::game::SetActorBodyTransform(s_Self, s_Hold) != 0)
                    coop::game::SetActorMtx(s_Self, s_Hold);
            }
            if (explode)
                s_Holding = false;
            if (explode && s_Self != 0) {
                const int rc = coop::game::IsActorListed(s_Self) ? coop::game::DetonateRemoteBomb(s_Self) : -50;
                Logging.Log("[botw-coop] test losse bom : ontsteking gevraagd (rc=%d)", rc);
            }
        }
#endif
        for (int s = 0; s < CopySlots; s++)
            ApplyRemote(s, st.m_Pos, coop::players::RowScope(s / Slots, stage));
        PublishPartnerBombs();
        PublishBlasts();
        UpdateShields();
    }

}
