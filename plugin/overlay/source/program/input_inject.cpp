#include "input_inject.hpp"
#include <atomic>
#include "anim_state.hpp"
#include "arrows.hpp"
#include "key_icons.hpp"
#include "key_tips.hpp"
#include "notify.hpp"
#include "warp.hpp"
#include "status.hpp"
#include "gear.hpp"
#include "vehicle.hpp"
#include "wild_horses.hpp"
#include "horse_roll.hpp"
#include "horse.hpp"
#include "warmth.hpp"
#include "weapons.hpp"
#include "transfers.hpp"
#include "bombs.hpp"
#include "burning.hpp"
#include "campfire.hpp"
#include "fire.hpp"
#include "ice.hpp"
#include "rune_share.hpp"
#include "shock.hpp"
#include "switches.hpp"
#include "trees.hpp"
#include "grass.hpp"
#include "vanish.hpp"
#include "world_probe.hpp"
#include "torches.hpp"
#include "give_count.hpp"
#include "gyro.hpp"
#include "tilt.hpp"
#include "gesture.hpp"
#include "host_wait.hpp"
#include "switch_ai.hpp"
#include "champion_fx.hpp"

#include "clock.hpp"
#include "beast_rotate.hpp"
#include "critters.hpp"
#include "cutscene.hpp"
#include "dialogue.hpp"
#include "dynsym.hpp"
#include "enemy_life.hpp"
#include "enemy_presence.hpp"
#include "night_enemies.hpp"
#include "flags.hpp"
#include "objects.hpp"
#include "map_marker.hpp"
#include "partner_ui.hpp"
#include "map_share.hpp"
#include "menu_give.hpp"
#include "mouse_input.hpp"
#include "mouse_moves.hpp"
#include "minigame.hpp"
#include "minigame_menu.hpp"
#include "minigame_ramp.hpp"
#include "minigame_signs.hpp"
#include "pvp.hpp"
#include "tpa.hpp"
#include "worlds.hpp"
#include "rupees.hpp"
#include "item_share.hpp"
#include "quest_share.hpp"
#include "game.hpp"
#include "pops.hpp"
#include "remote_actor.hpp"
#include "session.hpp"
#include "world_sync.hpp"
#include "moon_sync.hpp"
#include "sky_sync.hpp"
#include "ruta_telemetry.hpp"
#ifdef COOP_REMOTE_PAD
#include "remote_pad_aim.hpp"
#endif

#include "lib.hpp"
#include <lib/log/logger_mgr.hpp>

#include <algorithm>
#include <cstdint>
#include <cstdio>

/*
 * Hooks sur les lectures d'etat de manette du SDK (nn::hid::GetNpadState(s)),
 * resolues par nom, donc independantes de la version du jeu. Deux usages :
 *
 *  1. "Battement d'image" : le jeu lit la manette une fois par image depuis son
 *     fil principal. On s'en sert pour executer notre code dans ce fil (creation
 *     et deplacement de l'acteur distant), sans connaitre l'adresse de la boucle
 *     principale du jeu.
 *
 *  2. Outil de test (-DCOOP_INPUT_SCRIPT uniquement) : ajout d'appuis programmes,
 *     pour faire avancer le jeu sans personne aux commandes.
 */
namespace coop::input_inject {

    namespace {

        /* Welke delen kosten het meest over hetzelfde stuk als de regel "perf", en hoeveel er dan te doen is. */
        [[maybe_unused]] void LogParts(const char* const* names, std::uint64_t* us, int count, std::uint64_t frames) {
            char text[400] = "";
            int length = 0;
            for (int n = 0; n < 10; n++) {
                int best = 0;
                for (int i = 1; i < count; i++)
                    if (us[i] > us[best])
                        best = i;
                if (us[best] < frames)
                    break; /* minder dan 1 us per beeld */
                length += std::snprintf(text + length, sizeof(text) - length, "%s%s %lu", n != 0 ? ", " : "", names[best], us[best] / frames);
                us[best] = 0;
                if (length >= static_cast<int>(sizeof(text)) - 40)
                    break;
            }
            std::fill(us, us + count, 0);
            float pos[3];
            int pops = coop::remote_actor::PuppetPos(pos), id = 0;
            for (int i = 0; i < coop::pops::Extra; i++)
                pops += coop::pops::At(i, id, pos);
            Logging.Log("[botw-coop] perf (onderdelen) : %d acteurs, %d pop(pen), us per beeld : %s", coop::game::ListedActorCount(), pops, text);
        }

        /*
         * Etat d'une manette : disposition de HidNpadCommonState dans libnx
         * (switch/services/hid.h), commune aux styles FullKey / Handheld / JoyDual.
         */
        struct NpadState {
            std::uint64_t m_SamplingNumber;
            std::uint64_t m_Buttons;
            std::int32_t  m_StickLX;
            std::int32_t  m_StickLY;
            std::int32_t  m_StickRX;
            std::int32_t  m_StickRY;
            std::uint32_t m_Attributes;
            std::uint32_t m_Reserved;
        };
        static_assert(sizeof(NpadState) == 0x28);

        /* Compteur systeme et sa frequence (registres ARMv8 cntpct_el0 / cntfrq_el0). */
        std::uint64_t ReadTick() {
            return svcGetSystemTick();
        }

        std::uint64_t ReadTickFreq() {
            std::uint64_t value;
            __asm__ volatile("mrs %0, cntfrq_el0" : "=r"(value));
            return value;
        }

        std::uint64_t s_StartTick = 0;
        std::uint64_t s_TickFreq = 0;
        std::uint64_t s_Calls = 0;
        std::uint32_t s_LastFrameMs = 0;

        std::uint32_t NowMs() {
            const std::uint64_t ticks = ReadTick() - s_StartTick;
            return static_cast<std::uint32_t>(ticks * 1000 / s_TickFreq);
        }

#ifdef COOP_INPUT_SCRIPT
        /* Bits de HidNpadButton (libnx). */
        constexpr std::uint64_t ButtonA  = 1ull << 0;
        constexpr std::int32_t  StickMax = 0x7FFF;

        /*
         * Une etape du script : entre m_FromMs et m_ToMs (temps depuis le chargement
         * du plugin), appuie pendant m_PulseMs toutes les m_PeriodMs (m_PeriodMs = 0 :
         * maintien continu).
         */
        struct Step {
            std::uint32_t m_FromMs;
            std::uint32_t m_ToMs;
            std::uint32_t m_PeriodMs;
            std::uint32_t m_PulseMs;
            std::uint64_t m_Buttons;
            std::int32_t  m_StickLX;
            std::int32_t  m_StickLY;
        };

        /*
         * Script "nouvelle partie", a utiliser sur un dossier de donnees NEUF.
         * Constats (2026-11-10) : des appuis sur A suffisent a lancer la nouvelle
         * partie ; la position devient valide vers 70 s ; le joueur a la main vers
         * 145 s. Une version precedente appuyait aussi sur X et + pour passer les
         * cinematiques : selon le moment, + ouvrait le menu pause.
         */
#ifdef COOP_SCRIPT_CHECK
        /* Controle zonder speler (bestaande testpartij) : A op het titelscherm (Doorgaan), daarna niets behalve
           op 250-256 s pijltje omhoog vasthouden (runenwiel) voor een opname van het venster. */
        constexpr std::uint64_t DpadUp = 1ull << 13;
        constexpr Step s_Script[] = {
            {  30000, 240000, 3000, 250, ButtonA, 0, 0 },
            { 250000, 256000,    0,   0, DpadUp, 0, 0 },
        };
#else
        constexpr Step s_Script[] = {
            {  30000,  75000, 3000, 250, ButtonA, 0, 0 },
            { 150000, 180000,    0,   0, 0,       0, StickMax },
            { 181000, 200000,    0,   0, 0,       StickMax, 0 },
            { 201000, 230000,    0,   0, 0,       0, -StickMax },
            /* Ensuite, pour les tests longs : aller-retour de 8 s toutes les 40 s, sans fin. */
            { 240000, 0xFFFFFFFF, 40000, 8000, 0, 0, StickMax },
            { 260000, 0xFFFFFFFF, 40000, 8000, 0, 0, -StickMax },
        };
#endif

        int s_LastLoggedStep = -1;

        void ApplyScript(NpadState* states, int count, std::uint32_t now) {
            for (int i = 0; i < static_cast<int>(sizeof(s_Script) / sizeof(s_Script[0])); i++) {
                const Step& step = s_Script[i];
                if (now < step.m_FromMs || now >= step.m_ToMs)
                    continue;
                if (step.m_PeriodMs != 0 && ((now - step.m_FromMs) % step.m_PeriodMs) >= step.m_PulseMs)
                    continue;

                if (i != s_LastLoggedStep) {
                    s_LastLoggedStep = i;
                    Logging.Log("[botw-coop] input: stap %d actief op t=%u ms (knoppen 0x%lx, stick %d,%d), %lu keer gelezen",
                        i, now, step.m_Buttons, step.m_StickLX, step.m_StickLY, s_Calls);
                }

                /* Le joueur 2 part dans l'autre sens, pour que les deux instances
                   d'un test a deux n'aient pas la meme trajectoire. */
                const std::int32_t mirror = (coop::session::g_LocalId == 2) ? -1 : 1;

                for (int j = 0; j < count; j++) {
                    states[j].m_Buttons |= step.m_Buttons;
                    if (step.m_StickLX != 0)
                        states[j].m_StickLX = step.m_StickLX * mirror;
                    if (step.m_StickLY != 0)
                        states[j].m_StickLY = step.m_StickLY;
                }
            }
        }
#endif

        std::atomic<std::uint64_t> s_MinusMs { 0 };

        /*
         * Het spel leest elk beeld alle spelers (1 tot 8 en handheld) en stijlen, en meer dan een daarvan kan verbonden
         * zijn (twee controllers ingesteld, of een controller en handheld). Werden die los van elkaar bekeken, dan brak de
         * tweede, met de knop los, elk beeld het vasthouden op de eerste af. Daarom : de laatste stand per controller, en
         * alle knoppen samen naar de filters.
         */
        struct Pad {
            char          m_Style = 0;       /* 0 = vrij */
            std::uint32_t m_Id = 0;
            std::uint64_t m_Buttons = 0, m_Ms = 0;
        };
        Pad s_Pads[12];
        const Pad* s_StickPad = nullptr;     /* waar een stick het laatst ingedrukt werd : daar gaat een klik terug */

        Pad* FindPad(char style, std::uint32_t id, bool add) {
            for (auto& p : s_Pads)
                if (p.m_Style == style && p.m_Id == id)
                    return &p;
            for (auto& p : s_Pads)
                if (add && p.m_Style == 0) {
                    p.m_Style = style;
                    p.m_Id = id;
                    Logging.Log("[botw-coop] input : verbonden controller, stijl %c, speler-id %u", style, id);
                    return &p;
                }
            return nullptr;
        }

        /* Knoppen van alle verbonden controllers samen, met deze lezing erin. */
        std::uint64_t MergePads(Pad* pad, std::uint64_t buttons) {
            constexpr std::uint64_t StaleMs = 1000, Sticks = 0x30;
            const std::uint64_t now = coop::clock::NowMs();
            if (pad != nullptr) {
                pad->m_Buttons = buttons;
                pad->m_Ms = now;
                if ((buttons & Sticks) != 0)
                    s_StickPad = pad;
            }
            for (const auto& p : s_Pads)
                if (now - p.m_Ms < StaleMs)
                    buttons |= p.m_Buttons;
            return buttons;
        }

        void OnPadRead(NpadState* states, int count, std::uint32_t id, const char* style = "?") {
            (void)style;
            s_Calls++;
            const std::uint32_t now = NowMs();
            if (states != nullptr && count > 0 && (states[0].m_Attributes & 1) != 0 && states[0].m_Buttons != 0)
                coop::key_icons::Pressed();
            /* Toetsenbord en muis : voor alles hieronder gewoon knoppen en een rechterstick van deze controller. */
            if (coop::mouse_input::Output mouse; states != nullptr && count > 0 && (states[0].m_Attributes & 1) != 0
                    && coop::mouse_input::Read(states[0].m_Buttons, mouse))
                for (int i = 0; i < count; i++) {
                    if (mouse.m_Own) {   /* eigen toetsen voor deze situatie, in plaats van die van Ryujinx */
                        const auto pad = coop::situation::Instead({ states[i].m_Buttons, states[i].m_StickLX, states[i].m_StickLY, states[i].m_StickRX,
                            states[i].m_StickRY }, mouse.m_Sticks);
                        states[i].m_Buttons = pad.m_Buttons;
                        states[i].m_StickLX = pad.m_LX;
                        states[i].m_StickLY = pad.m_LY;
                        states[i].m_StickRX = pad.m_RX;
                        states[i].m_StickRY = pad.m_RY;
                    }
                    if (mouse.m_Stick) {
                        constexpr std::uint64_t StickRMask = 0xfull << 20;
                        states[i].m_Buttons &= ~StickRMask;
                        states[i].m_StickRX = mouse.m_StickRX;
                        states[i].m_StickRY = mouse.m_StickRY;
                    }
                    states[i].m_Buttons = (states[i].m_Buttons | mouse.m_Buttons) & ~mouse.m_Dead;
                    /* Muis in een menu ; wie zelf de stick gebruikt gaat voor. */
                    if (constexpr int Still = 8000; (mouse.m_StickLX != 0 || mouse.m_StickLY != 0) && states[i].m_StickLX > -Still && states[i].m_StickLX < Still
                            && states[i].m_StickLY > -Still && states[i].m_StickLY < Still) {
                        states[i].m_StickLX = mouse.m_StickLX;
                        states[i].m_StickLY = mouse.m_StickLY;
                    }
                }
            /* Min-knop (HidNpadButton_Minus, bit 11) : de kaart gaat open, map_marker.cpp zet de stempel dan
               meteen op de echte plek van de partner. */
            for (int i = 0; states != nullptr && i < count && i < 8; i++)
                if ((states[i].m_Buttons >> 11) & 1) {
                    s_MinusMs.store(coop::clock::NowMs(), std::memory_order_relaxed);
                    break;
                }

            /*
             * Battement d'image : le jeu peut lire plusieurs styles de manette dans la
             * meme image ; on ne declenche qu'une fois par tranche de 10 ms.
             */
            if (now - s_LastFrameMs >= 10) {
                s_LastFrameMs = now;

                /*
                 * Mesure : duree du travail du plugin dans le fil du jeu, et intervalle
                 * entre deux images (cadence reelle du jeu). Bilan toutes les 900 images.
                 */
                static std::uint64_t s_PrevUs = 0, s_SumUs = 0, s_MaxUs = 0, s_SumGapUs = 0, s_MaxGapUs = 0, s_N = 0;
                /* Valeurs de chaque image du bilan, pour la mediane et le 95e centile (P95). */
                constexpr std::uint64_t PerfWindow = 900;
                static std::uint32_t s_SpentUs[PerfWindow], s_GapUs[PerfWindow];
                static std::uint64_t s_GapN = 0, s_AllQueries = 0;
                const std::uint64_t t0 = coop::clock::NowUs();
                if (s_PrevUs != 0) {
                    const std::uint64_t gap = t0 - s_PrevUs;
                    s_SumGapUs += gap;
                    if (gap > s_MaxGapUs)
                        s_MaxGapUs = gap;
                    if (s_GapN < PerfWindow)
                        s_GapUs[s_GapN++] = gap > 0xffffffffu ? 0xffffffffu : static_cast<std::uint32_t>(gap);
                }
                s_PrevUs = t0;

                /* Temps de chaque module : de duurste drie bij een piek en de duurste tien van het bilan "perf"
                   (altijd), en alles met het bilan (COOP_PERF_DETAIL). */
                enum Part {
                    Start, Anim, Notify, Warp, Status, Gear, Weapons, Mounts, Transfers, Bombs, Fire, Campfire, Ice, Switches, Trees, Vanish,
                    Probe, Torches, Gyro, SwitchAI, Runes, Remote, Pops, Marks, World, Flags, Night, Presence, Enemies, Cutscenes, Beast,
                    Objects, MapMarker, MapShare, Pvp, ItemShare, Rest, PartCount,
                };
                static constexpr const char* s_PartNames[] = { "debut", "anim", "notify", "warp", "status",
                    "armure", "armes", "paard en voertuig", "geven", "bombes", "feu", "kampvuur", "glace", "boutons", "bomen", "destruction", "wereldproef",
                    "torches", "gyro", "ia", "runes", "distant", "poppen 2 en 3", "naam en hart", "monde", "drapeaux", "nachtvijanden", "vijandkopieen", "ennemis",
                    "cinematiques", "creatures", "objets", "carte", "carte partagee", "elkaar raken", "kleding", "rest" };
                static_assert(sizeof(s_PartNames) / sizeof(s_PartNames[0]) == PartCount);
                std::uint32_t partNow[PartCount] = {};
                static std::uint64_t s_PartUs[PartCount] = {};
#ifdef COOP_PERF_DETAIL
                static std::uint64_t s_PrevQueries = 0;
                static std::uint64_t s_PartMax[PartCount] = {};
#endif
                std::uint64_t tPart = coop::clock::NowUs();
                auto mark = [&](Part part) {
                    const std::uint64_t now2 = coop::clock::NowUs();
                    partNow[part] = static_cast<std::uint32_t>(now2 - tPart);
#ifdef COOP_PERF_DETAIL
                    if (now2 - tPart > s_PartMax[part])
                        s_PartMax[part] = now2 - tPart;
#endif
                    s_PartUs[part] += now2 - tPart;
                    tPart = now2;
                };
#define COOP_PART(part) mark(Part::part)
                coop::game::OnFrameStart();
#ifdef COOP_REMOTE_PAD
                coop::game::DropHoldOnFrame();
#endif
                COOP_PART(Start);
                coop::anim_state::OnFrame();
                coop::gesture::OnFrame();
                COOP_PART(Anim);
                coop::notify::OnFrame();
                coop::host_wait::OnFrame();
                COOP_PART(Notify);
                coop::warp::OnFrame();
                COOP_PART(Warp);
                coop::status::OnFrame();
                COOP_PART(Status);
                coop::gear::OnFrameLocal();
                COOP_PART(Gear);
                coop::weapons::OnFrameLocal();
                COOP_PART(Weapons);
                coop::vehicle::OnFrameLocal();
                coop::horse::OnFrameLocal();
                COOP_PART(Mounts);
                coop::mail::OnFrame();
                coop::transfers::OnFrame();
                COOP_PART(Transfers);
                coop::bombs::OnFrame();
                COOP_PART(Bombs);
                coop::fire::OnFrame();
                coop::arrows::OnFrame();
                coop::shock::OnFrame();
                COOP_PART(Fire);
                coop::campfire::OnFrame();
                coop::burning::OnFrame();
                coop::warmth::OnFrame();
                COOP_PART(Campfire);
                coop::ice::OnFrame();
                COOP_PART(Ice);
                coop::switches::OnFrame();
                COOP_PART(Switches);
                coop::trees::OnFrame();
                coop::grass::OnFrame();
                COOP_PART(Trees);
                coop::vanish::OnFrame();
                COOP_PART(Vanish);
                coop::world_probe::OnFrame();
                COOP_PART(Probe);
                coop::torches::OnFrame();
                COOP_PART(Torches);
                coop::gyro::OnFrame();
                COOP_PART(Gyro);
                coop::switch_ai::OnFrame();
                COOP_PART(SwitchAI);
                coop::rune_share::OnFrame(); /* voor de pop (straal) en voor enemy_life (wie leidt een voorwerp) */
                COOP_PART(Runes);
                coop::remote_actor::OnFrame();
                coop::vehicle::OnFrameParked();
                coop::horse::OnFrameParked();
                COOP_PART(Remote);
                coop::pops::OnFrame();
                COOP_PART(Pops);
                coop::partner_ui::OnFrame();
                COOP_PART(Marks);
                coop::world_sync::OnFrame();
                coop::moon_sync::OnFrame();
                coop::sky_sync::OnFrame();
                COOP_PART(World);
                coop::flags::OnFrame();
                coop::worlds::OnFrame();
                COOP_PART(Flags);
                coop::night_enemies::OnFrame();
                COOP_PART(Night);
                coop::enemy_presence::OnFrame();
                coop::critters::OnFrame();
                COOP_PART(Presence);
                coop::horse_roll::OnFrame();
                coop::wild_horses::OnFrame();
                coop::enemy_life::OnFrame();
                COOP_PART(Enemies);
                coop::cutscene::OnFrame();
                coop::dialogue::OnFrame();
                COOP_PART(Cutscenes);
                coop::beast_rotate::OnFrame();
                COOP_PART(Beast);
                coop::objects::OnFrame();
                COOP_PART(Objects);
                coop::map_marker::OnFrame();
                COOP_PART(MapMarker);
                coop::map_share::OnFrame();
                COOP_PART(MapShare);
                coop::pvp::OnFrame();
                COOP_PART(Pvp);
                coop::item_share::OnFrame();
                coop::quest_share::OnFrame();
                COOP_PART(ItemShare);
                coop::tpa::OnFrame();
                coop::rupees::OnFrame();
                coop::minigame::OnFrame();
                coop::minigame_ramp::OnFrame();
                coop::minigame_menu::OnFrame();
                coop::key_tips::OnFrame();
                coop::mouse_moves::OnFrame();
                COOP_PART(Rest);
#if defined(COOP_TEST_RUTA) && defined(COOP_REMOTE_PAD)
                coop::ruta_telemetry::OnFrame();
#endif
#undef COOP_PART

                const std::uint64_t spent = coop::clock::NowUs() - t0;
                /* Een piek : welke modules, en of het steeds hetzelfde beeld van de ronde van zes is. */
                static std::uint64_t s_Tick = 0, s_SpikeLogUs = 0, s_Spikes = 0;
                s_Tick++;
                if (spent > 5000 && ++s_Spikes != 0 && t0 - s_SpikeLogUs > 10000000) {
                    if (partNow[Start] > 20000) {
                        const auto& c = coop::game::LastFrameStartCost();
                        Logging.Log("[botw-coop] perf (piek) debut : lijst %u us (%d acteurs), %u geheugenvragen, cache %s",
                            c.m_WalkUs, c.m_Actors, c.m_Queries, c.m_Flushed ? "net geleegd" : "niet geleegd");
                    }
                    int top[3] = { 0, 0, 0 };
                    for (int& best : top) {
                        for (int i = 0; i < PartCount; i++)
                            if (partNow[i] > partNow[best])
                                best = i;
                        Logging.Log("[botw-coop] perf (piek) : %s %u us van %lu us, beeld %lu van 6, %lu pieken tot nu toe", s_PartNames[best],
                            partNow[best], spent, s_Tick % 6, s_Spikes);
                        partNow[best] = 0;
                    }
                    s_SpikeLogUs = t0;
                }
                s_SumUs += spent;
                if (spent > s_MaxUs)
                    s_MaxUs = spent;
                s_SpentUs[s_N] = spent > 0xffffffffu ? 0xffffffffu : static_cast<std::uint32_t>(spent);
                if (++s_N >= PerfWindow) {
                    const std::uint64_t avgGap = s_SumGapUs / s_N;
                    /* Rang k (0 = plus petit) d'un tableau de n valeurs ; le tableau est remis a zero ensuite. */
                    auto rank = [](std::uint32_t* v, std::uint64_t n, std::uint64_t k) -> unsigned long {
                        if (n == 0)
                            return 0;
                        std::nth_element(v, v + k, v + n);
                        return v[k];
                    };
                    const unsigned long medSpent = rank(s_SpentUs, s_N, s_N / 2), p95Spent = rank(s_SpentUs, s_N, s_N * 95 / 100);
                    const unsigned long medGap = rank(s_GapUs, s_GapN, s_GapN / 2), p95Gap = rank(s_GapUs, s_GapN, s_GapN * 95 / 100);
                    Logging.Log("[botw-coop] perf: %lu beelden, gemiddelde tussentijd %lu us (%lu.%lu beelden/s), mediaan %lu us, P95 %lu us, max %lu us | plugin gemiddeld %lu us, mediaan %lu us, P95 %lu us, max %lu us | geweigerde leesacties %lu | geheugenvragen %lu per 100 beelden",
                        s_N, avgGap, avgGap ? 1000000 / avgGap : 0, avgGap ? (10000000 / avgGap) % 10 : 0, medGap, p95Gap, s_MaxGapUs,
                        s_SumUs / s_N, medSpent, p95Spent, s_MaxUs, coop::game::RefusedReads(), (coop::game::MemoryQueries() - s_AllQueries) * 100 / s_N);
                    s_AllQueries = coop::game::MemoryQueries();
                    s_GapN = 0;
#ifndef COOP_PERF_DETAIL
                    LogParts(s_PartNames, s_PartUs, PartCount, s_N);
#else
                    for (int i = 0; i < PartCount; ++i) {
                        if (s_PartUs[i] != 0)
                            Logging.Log("[botw-coop] perf (module) : %s gemiddeld %lu us/beeld, max %lu us",
                                s_PartNames[i], s_PartUs[i] / s_N, s_PartMax[i]);
                        s_PartUs[i] = 0;
                        s_PartMax[i] = 0;
                    }
                    Logging.Log("[botw-coop] perf (actors) : %d, svcQueryMemory %lu/beeld",
                        coop::game::ListedActorCount(), (coop::game::MemoryQueries() - s_PrevQueries) / s_N);
                    s_PrevQueries = coop::game::MemoryQueries();
#endif
                    s_SumUs = s_MaxUs = s_SumGapUs = s_MaxGapUs = s_N = 0;
                }
            }

#ifdef COOP_INPUT_SCRIPT
            if (states != nullptr && count > 0)
                ApplyScript(states, count, now);
#endif
#ifdef COOP_REMOTE_PAD
            /* Outil de test : manette pilotee par le reseau (tools/pilot.py). */
            if (states != nullptr && count > 0) {
                static coop::session::RemotePadCommand s_LastPad;
                coop::session::g_RemotePad.Read(s_LastPad);
                auto command = s_LastPad;
                static RemotePadAim s_Aim;
                const auto nowMs = coop::clock::NowMs();
                /* Bij 5 tot 10 beelden per seconde kan een korte druk voorbij zijn voor het spel de controller leest (23-12-2026) :
                   vanaf de eerste lezing telt hij nog minstens 50 ms, dus altijd een beeld. */
                if ((states[0].m_Attributes & 1) != 0) {
                    static std::uint64_t s_ReadSequence = 0, s_ReadUntil = 0;
                    static int s_ReadLogs = 0;
                    if (s_ReadSequence != command.sequence) {
                        s_ReadSequence = command.sequence;
                        s_ReadUntil = nowMs + 50;
                        if (command.buttons != 0 && s_ReadLogs++ < 200)
                            Logging.Log("[botw-coop] pad : knoppen %lx, stick %d %d gelezen (stijl %s, %s)", static_cast<unsigned long>(command.buttons),
                                command.x, command.y, style, nowMs < command.until ? "op tijd" : "te laat, toch een beeld ingedrukt");
                    }
                    if (command.until < s_ReadUntil)
                        command.until = s_ReadUntil;
                }
                const auto input = (states[0].m_Attributes & 1) != 0
                    ? s_Aim.Apply(nowMs, command.buttons, command.until)
                    : RemotePadAim::Input{0, false};
                if (input.buttons != 0 || input.useSticks) {
                    const auto cmd = command.sequence;
                    auto buttons = input.buttons;
                    int x = input.useSticks ? command.x : 0;
                    int y = input.useSticks ? command.y : 0;
                    /* Bit 63 : demande de liste des acteurs proches (une fois par commande). */
                    if (buttons >> 63) {
                        static std::uint64_t s_LastDump = 0;
                        if (cmd != s_LastDump) {
                            s_LastDump = cmd;
                            coop::game::LogNearbyActors(80.0f, 500.0f);
                            coop::objects::LogActorFlags();
                        }
                        buttons &= ~(1ull << 63);
                    }
#ifdef COOP_TEST_RUTA
                    /* Bit 40 : parade chronometree en images (laser de Ganon). A est ajoute pendant 2 images, X images
                       (champ X du stick) apres le debut de la sequence surveillee par la telemetrie de combat
                       (anim_state::Watch). Le pilote tient ZL dans la meme commande ; le stick reste neutre. */
                    if ((buttons >> 40) & 1) {
                        char seq[4];
                        std::uint32_t start = 0;
                        const auto elapsed = coop::anim_state::Frames()
                            - (coop::anim_state::Watched(seq, sizeof(seq), &start) != 0 ? start : coop::anim_state::Frames());
                        if (x > 0 && elapsed >= static_cast<std::uint32_t>(x) && elapsed < static_cast<std::uint32_t>(x) + 2) {
                            buttons |= 0x1;  /* A */
                            if (coop::ruta_telemetry::g_ParryFrame.exchange(start + static_cast<std::uint32_t>(x),
                                    std::memory_order_relaxed) != start + static_cast<std::uint32_t>(x))
                                Logging.Log("[botw-coop] test : getimede parade, A op beeld +%u van de gevolgde reeks", elapsed);
                        }
                        buttons &= ~(1ull << 40);
                        x = 0;
                        y = 0;
                    }
#endif
#ifdef COOP_TEST_REMOVE_EQUIPPED
                    /* Bit 46 : essai, retire l'arme equipee (weapons.cpp, game::DebugRemoveEquippedWeapon). */
                    if ((buttons >> 46) & 1) {
                        static std::uint64_t s_LastRemove = 0;
                        if (cmd != s_LastRemove) {
                            s_LastRemove = cmd;
                            coop::weapons::g_TestRemoveEquipped.fetch_add(1, std::memory_order_release);
                        }
                        buttons &= ~(1ull << 46);
                    }
#endif
#ifdef COOP_TEST_CHAMPION_FX
                    if ((buttons >> 45) & 1) {
                        static std::uint64_t lastFxCommand = 0;
                        if (cmd != lastFxCommand) {
                            lastFxCommand = cmd;
                            coop::champion_fx::DebugEmit(x < 0 ? coop::champion_fx::Lightning : coop::champion_fx::Wind);
                        }
                        buttons &= ~(1ull << 45);
                    }
#endif
#ifdef COOP_TEST_BOMB_SELF
                    /* Bit 47 : essai bombe seule (bombs.cpp) : un appui cree, le suivant fait exploser. */
                    if ((buttons >> 47) & 1) {
                        static std::uint64_t s_LastBomb = 0;
                        if (cmd != s_LastBomb) {
                            s_LastBomb = cmd;
                            coop::bombs::g_TestStep.fetch_add(1, std::memory_order_release);
                        }
                        buttons &= ~(1ull << 47);
                    }
#endif
#ifdef COOP_TEST_VANISH
                    /* Bit 47 : essai objet detruit (vanish.cpp, NOTES 6.28). */
                    if ((buttons >> 47) & 1) {
                        static std::uint64_t s_LastVanish = 0;
                        if (cmd != s_LastVanish) {
                            s_LastVanish = cmd;
                            coop::vanish::g_TestStep.fetch_add(1, std::memory_order_release);
                        }
                        buttons &= ~(1ull << 47);
                    }
#endif
#ifdef COOP_TEST_SWAI
                    /* Bit 47 : essai interrupteur a IA On/Off (switch_ai.cpp, NOTES 6.35). */
                    if ((buttons >> 47) & 1) {
                        static std::uint64_t s_LastSwai = 0;
                        if (cmd != s_LastSwai) {
                            s_LastSwai = cmd;
                            coop::switch_ai::g_TestStep.fetch_add(1, std::memory_order_release);
                        }
                        buttons &= ~(1ull << 47);
                    }
#endif
#ifdef COOP_TEST_GYRO
                    /* Bit 47 : essai plateau gyroscopique (gyro.cpp, NOTES 6.31). */
                    if ((buttons >> 47) & 1) {
                        static std::uint64_t s_LastGyro = 0;
                        if (cmd != s_LastGyro) {
                            s_LastGyro = cmd;
                            coop::gyro::g_TestStep.fetch_add(1, std::memory_order_release);
                        }
                        buttons &= ~(1ull << 47);
                    }
#endif
#ifdef COOP_TEST_TORCH
                    /* Bit 47 : allumage d'essai, ou extinction si LX est negatif. */
                    if ((buttons >> 47) & 1) {
                        static std::uint64_t s_LastTorch = 0;
                        if (cmd != s_LastTorch) {
                            s_LastTorch = cmd;
                            auto& step = x < 0 ? coop::torches::g_TestOffStep : coop::torches::g_TestStep;
                            step.fetch_add(1, std::memory_order_release);
                        }
                        buttons &= ~(1ull << 47);
                        x = 0;
                    }
#endif
#ifdef COOP_TEST_ICE_LOCAL
                    /* Bit 47 : essai pilier de glace (ice.cpp, NOTES 6.25) : un appui cree, le suivant retire. */
                    if ((buttons >> 47) & 1) {
                        static std::uint64_t s_LastIce = 0;
                        if (cmd != s_LastIce) {
                            s_LastIce = cmd;
                            coop::ice::g_TestStep.fetch_add(1, std::memory_order_release);
                        }
                        buttons &= ~(1ull << 47);
                    }
#endif
#if defined(COOP_TEST_FIRE_SEND) || defined(COOP_TEST_FIRE_LOCAL)
                    /* Bit 47 : essai depart de feu annonce, ou boule de feu locale (fire.cpp, NOTES 6.24). */
                    if ((buttons >> 47) & 1) {
                        static std::uint64_t s_LastFire = 0;
                        if (cmd != s_LastFire) {
                            s_LastFire = cmd;
                            coop::fire::g_TestStep.fetch_add(1, std::memory_order_release);
                        }
                        buttons &= ~(1ull << 47);
                    }
#endif
#ifdef COOP_TEST_KIT
                    /* Bit 47 (43 haalt RemotePadAim weg) : klap van X op de dichtstbijzijnde grote baas (Y < 0 : ook de laatste) ; X < 0 : doen alsof de
                       Beesten nog niet bevrijd zijn, aan of uit (flags.cpp). */
                    if ((buttons >> 47) & 1) {
                        static std::uint64_t s_LastBoss = 0;
                        if (cmd != s_LastBoss) {
                            s_LastBoss = cmd;
                            if (x > 0) {
                                coop::enemy_life::DebugHurtBoss(static_cast<int>(x), y < 0);
                            } else {
                                const bool open = !coop::flags::g_TestRelicOpen.load(std::memory_order_relaxed);
                                coop::flags::g_TestRelicOpen.store(open, std::memory_order_relaxed);
                                Logging.Log("[botw-coop] quest : TESTTOOL, doen alsof de Beesten nog niet bevrijd zijn : %s", open ? "aan" : "uit");
                            }
                        }
                        buttons &= ~(1ull << 47);
                        x = 0;
                        y = 0;
                    }
#endif
                    /* Bit 62 : essai chute d'un Bokoblin pres du joueur. */
                    if ((buttons >> 62) & 1) {
                        static std::uint64_t s_LastDrop = 0;
                        if (cmd != s_LastDrop) {
                            s_LastDrop = cmd;
                            coop::game::DropNearestEnemy(40.0f, 6.0f);
                        }
                        buttons &= ~(1ull << 62);
                    }
                    /* Bit 61 : points de vie des ennemis proches. */
                    if ((buttons >> 61) & 1) {
                        static std::uint64_t s_LastLife = 0;
                        if (cmd != s_LastLife) {
                            s_LastLife = cmd;
                            coop::game::LogEnemyLife(200.0f);
                        }
                        buttons &= ~(1ull << 61);
                    }
                    /* Bit 60 : enleve 5 points de vie a l'ennemi de carte le plus proche. */
                    if ((buttons >> 60) & 1) {
                        static std::uint64_t s_LastHurt = 0;
                        if (cmd != s_LastHurt) {
                            s_LastHurt = cmd;
                            /* Champ X du stick > 0 : tous les ennemis a moins de X m mis a 1 point de vie. */
                            const int radius = x;
                            if (radius > 0)
                                coop::enemy_life::DebugWeakenAll(static_cast<float>(radius), y < 0 ? 0 : 1);
                            else
                                coop::enemy_life::DebugHurtNearest(5);
                        }
                        buttons &= ~(1ull << 60);
                        x = 0;
                        y = 0;
                    }
                    /* Bit 57 : vie locale mise a 1 cœur (essai de l'alerte « en danger »). */
                    if ((buttons >> 57) & 1) {
                        static std::uint64_t s_LastHp = 0;
                        if (cmd != s_LastHp) {
                            s_LastHp = cmd;
                            coop::status::DebugHurtSelf();
                        }
                        buttons &= ~(1ull << 57);
                    }
                    /* Bit 56 : Link souleve de 50 m (essai de chute mortelle et du sauvetage). */
                    if ((buttons >> 56) & 1) {
                        static std::uint64_t s_LastLift = 0;
                        if (cmd != s_LastLift) {
                            s_LastLift = cmd;
                            coop::warp::DebugLift(50.0f);
                        }
                        buttons &= ~(1ull << 56);
                    }
                    /* Bit 55 : voyage du jeu vers un sanctuaire ou une tour a plus de 300 m (essai). */
                    if ((buttons >> 55) & 1) {
                        static std::uint64_t s_LastTravel = 0;
                        if (cmd != s_LastTravel) {
                            s_LastTravel = cmd;
                            coop::warp::DebugTravel();
                        }
                        buttons &= ~(1ull << 55);
                    }
                    /* Bit 54 : amene le Bokoblin de carte le plus proche a 8 m devant le joueur, au sol
                       (essai de combat : l'ennemi attaque au lieu que le pilote doive marcher jusqu'a lui). */
                    if ((buttons >> 54) & 1) {
                        static std::uint64_t s_LastBring = 0;
                        if (cmd != s_LastBring) {
                            s_LastBring = cmd;
                            coop::game::DropNearestEnemy(1.5f, 8.0f);
                        }
                        buttons &= ~(1ull << 54);
                    }
                    /* Bit 50 : voyage du jeu vers le point de voyage le plus proche de (x, z), donnes en metres
                       dans les champs du stick (essai : aller voir d'autres ennemis hors du plateau). */
                    if ((buttons >> 50) & 1) {
                        static std::uint64_t s_LastGoTo = 0;
                        if (cmd != s_LastGoTo) {
                            s_LastGoTo = cmd;
                            coop::warp::DebugTravelNear(static_cast<float>(x), static_cast<float>(y));
                        }
                        buttons &= ~(1ull << 50);
                        x = 0;
                        y = 0;
                    }
                    /* Bits 49 puis 48 : Link pose en (x, y, z) a moins de 250 m (essai). Bit 49 : y = champ X
                       du stick, garde ; bit 48 : x, z = champs X, Y du stick, Link est pose. */
                    {
                        static float s_DebugY = 0.0f;
                        static std::uint64_t s_LastY = 0, s_LastPlace = 0;
                        /* Bits 48 en 49 samen : verre meetsprong naar (x, z), op de hoogte van het vorige bericht met bit 49. */
                        if (((buttons >> 48) & 3) == 3) {
                            if (cmd != s_LastPlace) {
                                s_LastPlace = cmd;
                                coop::warp::DebugFarJump(static_cast<float>(x), s_DebugY, static_cast<float>(y));
                            }
                            buttons &= ~(3ull << 48);
                            x = 0;
                            y = 0;
                        }
                        if ((buttons >> 49) & 1) {
                            if (cmd != s_LastY) {
                                s_LastY = cmd;
                                s_DebugY = static_cast<float>(x);
                            }
                            buttons &= ~(1ull << 49);
                            x = 0;
                            y = 0;
                        }
                        if ((buttons >> 48) & 1) {
                            if (cmd != s_LastPlace) {
                                s_LastPlace = cmd;
                                coop::warp::DebugPlaceAt(static_cast<float>(x), s_DebugY,
                                    static_cast<float>(y));
                            }
                            buttons &= ~(1ull << 48);
                            x = 0;
                            y = 0;
                        }
                    }
                    /* Bit 51 : Link pose devant le premier coffre de la sauvegarde de test (essai). */
                    if ((buttons >> 51) & 1) {
                        static std::uint64_t s_LastChest = 0;
                        if (cmd != s_LastChest) {
                            s_LastChest = cmd;
                            /* Champ X du stick non nul : coffre le plus proche (champ Y : cote), sinon le premier coffre. */
                            const float lx = static_cast<float>(x), ly = static_cast<float>(y);
                            if (lx > 0.5f)
                                coop::warp::DebugGoToNearestChest(ly);
                            else
                                coop::warp::DebugGoToFirstChest();
                        }
                        buttons &= ~(1ull << 51);
                        x = 0;
                        y = 0;
                    }
                    /* Bit 52 : cinematique de lune de sang demandee au jeu local, annoncee au partenaire (essai). */
                    if ((buttons >> 52) & 1) {
                        static std::uint64_t s_LastDemo = 0;
                        if (cmd != s_LastDemo) {
                            s_LastDemo = cmd;
                            coop::cutscene::DebugPlayDemo();
                        }
                        buttons &= ~(1ull << 52);
                    }
                    /* Bit 53 : Link pose a 12 m du Bokoblin actif le plus proche (essai de combat). */
                    if ((buttons >> 53) & 1) {
                        static std::uint64_t s_LastApproach = 0;
                        if (cmd != s_LastApproach) {
                            s_LastApproach = cmd;
                            coop::warp::DebugApproachEnemy(12.0f);
                        }
                        buttons &= ~(1ull << 53);
                    }
                    /* Bit 59 : decale de 4 m l'ennemi de carte le plus proche. Bit 58 : releve des positions. */
                    if ((buttons >> 58) & 3) {
                        static std::uint64_t s_LastPos = 0;
                        if (cmd != s_LastPos) {
                            s_LastPos = cmd;
                            if ((buttons >> 59) & 1)
                                coop::enemy_life::DebugNudgeNearest();
                            else
                                coop::enemy_life::DebugLogPositions();
                        }
                        buttons &= ~(3ull << 58);
                    }
                    /* Bit 44 : les axes de la commande PAD pilotent le stick droit. */
                    constexpr std::uint64_t RightStickCommand = 1ull << 44;
                    const bool rightStick = (buttons & RightStickCommand) != 0;
                    buttons &= ~RightStickCommand;
                    /* Diagnose (pijltjeskruis vasthouden opende geen wiel, 20-12-2026) : per stijl een regel per commando. */
                    if ((buttons & 0xF000) != 0) {
                        static std::uint64_t s_DiagCmd[3] = {};
                        const int k = style[0] == 'F' ? 0 : style[0] == 'H' ? 1 : 2;
                        if (s_DiagCmd[k] != cmd) {
                            s_DiagCmd[k] = cmd;
                            Logging.Log("[botw-coop] pad-diag : %s n=%d attr=%x knoppen %lx + %lx", style, count,
                                states[0].m_Attributes, static_cast<unsigned long>(states[0].m_Buttons), static_cast<unsigned long>(buttons));
                        }
                    }
                    for (int j = 0; j < count; j++) {
                        states[j].m_Buttons |= buttons;
                        if (x != 0 || y != 0) {
                            if (rightStick) {
                                states[j].m_StickRX = x;
                                states[j].m_StickRY = y;
                            } else {
                                states[j].m_StickLX = x;
                                states[j].m_StickLY = y;
                            }
                        }
                    }
                }
#if defined(COOP_TEST_RUTA)
                if ((states[0].m_Attributes & 1) != 0)
                    coop::ruta_telemetry::CapturePad(command.sequence, command.receivedUs,
                        (input.buttons & 1) != 0, (states[0].m_Buttons & 1) != 0);
#endif
            }
#endif
            /* De host is weg (host_wait.hpp) : geen knoppen, of alleen het open menu sluiten (B, + en -). */
            if (const auto pads = coop::host_wait::g_Pads.load(std::memory_order_relaxed); pads != coop::host_wait::Pads::Free)
                for (int i = 0; states != nullptr && i < count; i++) {
                    states[i].m_Buttons &= pads == coop::host_wait::Pads::MenuOnly ? 0xC02u : 0u;
                    states[i].m_StickLX = states[i].m_StickLY = states[i].m_StickRX = states[i].m_StickRY = 0;
                }
            if (coop::minigame::HoldPads())
                for (int i = 0; states != nullptr && i < count; i++) {
                    states[i].m_Buttons = 0;
                    states[i].m_StickLX = states[i].m_StickLY = 0;
                }
            /* Tekst van het bord of de spelleider : alleen A en B, Link blijft staan. */
            if (coop::minigame_signs::HoldPads())
                for (int i = 0; states != nullptr && i < count; i++) {
                    states[i].m_Buttons &= 3u;
                    states[i].m_StickLX = states[i].m_StickLY = states[i].m_StickRX = states[i].m_StickRY = 0;
                }
            /* Teleportation : maintien du clic du stick gauche, retenu du jeu pendant le maintien. */
            /* Decision prise une fois, sur l'etat le plus recent (indice 0 de GetNpadStates),
               puis appliquee au bit du stick gauche de tous les etats rendus. */
            /* Seulement pour un style de manette connecte (bit 0 de m_Attributes, HidNpadAttribute
               IsConnected de libnx) : les styles inutilises ont le bouton relache et casseraient le maintien. */
            const bool connected = states != nullptr && count > 0 && (states[0].m_Attributes & 1) != 0;
            Pad* pad = FindPad(style[0], id, connected);
            if (!connected && pad != nullptr)
                pad->m_Buttons = 0;
            if (connected) {
                coop::tilt::NoteStick(states[0].m_StickLX, states[0].m_StickLY);
                if (const auto run = coop::mouse_moves::Whistle(states[0].m_Buttons, states[0].m_StickLX, states[0].m_StickLY); run.m_Active)
                    for (int i = 0; i < count; i++)
                        states[i].m_Buttons = (states[i].m_Buttons & ~run.m_Clear) | run.m_Add;
                constexpr std::uint64_t StickL = 0x10;
                const std::uint64_t direction = coop::StickDirection(states[0].m_StickLX, states[0].m_StickLY, pad != nullptr ? pad->m_Buttons : 0);
                const std::uint64_t buttons = MergePads(pad, (states[0].m_Buttons & ~coop::StickLMask) | direction);
                const std::uint64_t filtered = coop::transfers::FilterPad(coop::menu_give::FilterPad(coop::minigame_menu::FilterPad(
                    coop::minigame::FilterPad(buttons, states[0].m_StickRX, states[0].m_StickRY))));
                const std::uint64_t withheld = buttons & ~filtered;
                coop::minigame_signs::NoteButtons(filtered);
                constexpr std::uint64_t StickR = 0x20;
                const std::uint64_t fromWarp = coop::warp::FilterPad(filtered);
                std::uint64_t ls = fromWarp & StickL;
                /* Zweefdoek open of afstappen bij een teleport : B of X die de mod even indrukt. */
                std::uint64_t pressed = (fromWarp & ~filtered & 0x6) | coop::minigame_menu::Press() | coop::minigame::Press();
                /* Rechter stick lang ingedrukt : tpahere / nee zeggen (tpa.hpp). */
                std::uint64_t rs = coop::tpa::FilterPad(filtered) & StickR;
                if (pad != s_StickPad) {
                    ls = rs = 0;
                    /* Nog nooit een stick ingedrukt, of die controller is weg : dan telt deze, anders kwam B of X van de mod nergens aan. */
                    if (s_StickPad != nullptr && coop::clock::NowMs() - s_StickPad->m_Ms < 1000)
                        pressed = 0;
                }
                const bool stickTaken = coop::menu_give::StickTaken();
                int steerX = 0, steerY = 0;
                const bool steer = pad == s_StickPad && coop::host_wait::g_Pads.load(std::memory_order_relaxed) == coop::host_wait::Pads::Free
                    && coop::warp::SteerStick(states[0].m_StickLX, states[0].m_StickLY, steerX, steerY);
                for (int j = 0; j < count; j++) {
                    states[j].m_Buttons = (states[j].m_Buttons & ~(withheld | StickL | StickR)) | ls | rs | pressed;
                    if (stickTaken) {
                        states[j].m_Buttons &= ~coop::StickLMask;
                        states[j].m_StickLX = states[j].m_StickLY = 0;
                    }
                    if (steer) {
                        states[j].m_StickLX = steerX;
                        states[j].m_StickLY = steerY;
                    }
                }
                /* ZR (boog spannen) : elkaar raken zoekt dan naar afgeschoten pijlen. De animatie heet in het spel
                   niet "BowCharge" in vak 0, dus de knop is de betrouwbare aanwijzing. */
                constexpr std::uint64_t ButtonZR = 0x200, ButtonZL = 0x100;
                if ((filtered & ButtonZL) == 0 && coop::anim_state::g_LocalGuard.load(std::memory_order_relaxed))
                    coop::anim_state::ReleaseGuard();
                if ((filtered & ButtonZR) != 0)
                    coop::pvp::g_BowHeldMs.store(coop::clock::NowMs(), std::memory_order_relaxed);
            }
            (void)states;
            (void)count;
        }

        /* Un couple de hooks (GetNpadState / GetNpadStates) par style de manette. */
        #define COOP_DEFINE_NPAD_HOOKS(name)                                                    \
            HOOK_DEFINE_TRAMPOLINE(name##State) {                                               \
                static void Callback(NpadState* out, const std::uint32_t& id) {                 \
                    Orig(out, id);                                                              \
                    OnPadRead(out, 1, id, #name);                                                   \
                }                                                                               \
            };                                                                                  \
            HOOK_DEFINE_TRAMPOLINE(name##States) {                                              \
                static int Callback(NpadState* out, int count, const std::uint32_t& id) {       \
                    const int n = Orig(out, count, id);                                         \
                    OnPadRead(out, n, id, #name);                                                   \
                    return n;                                                                   \
                }                                                                               \
            };

        COOP_DEFINE_NPAD_HOOKS(FullKey)
        COOP_DEFINE_NPAD_HOOKS(Handheld)
        COOP_DEFINE_NPAD_HOOKS(JoyDual)

        template<typename Hook>
        bool InstallByName(const char* mangled) {
            const auto addr = coop::dynsym::Find(mangled);
            if (addr == 0) {
                Logging.Log("[botw-coop] input: symbool niet gevonden : %s", mangled);
                return false;
            }
            Hook::InstallAtPtr(addr);
            return true;
        }

    }

    void Install() {
        s_StartTick = ReadTick();
        s_TickFreq = ReadTickFreq();
        if (s_TickFreq == 0) {
            Logging.Log("[botw-coop] input: tellerfrequentie is nul, controllerhooks niet geplaatst");
            return;
        }

        int ok = 0;
        ok += InstallByName<FullKeyState>  ("_ZN2nn3hid12GetNpadStateEPNS0_16NpadFullKeyStateERKj");
        ok += InstallByName<FullKeyStates> ("_ZN2nn3hid13GetNpadStatesEPNS0_16NpadFullKeyStateEiRKj");
        ok += InstallByName<HandheldState> ("_ZN2nn3hid12GetNpadStateEPNS0_17NpadHandheldStateERKj");
        ok += InstallByName<HandheldStates>("_ZN2nn3hid13GetNpadStatesEPNS0_17NpadHandheldStateEiRKj");
        ok += InstallByName<JoyDualState>  ("_ZN2nn3hid12GetNpadStateEPNS0_16NpadJoyDualStateERKj");
        ok += InstallByName<JoyDualStates> ("_ZN2nn3hid13GetNpadStatesEPNS0_16NpadJoyDualStateEiRKj");

#ifdef COOP_INPUT_SCRIPT
        Logging.Log("[botw-coop] input: %d/6 controllerhooks geplaatst ; TESTSCRIPT ACTIEF (tickfrequentie %lu Hz)", ok, s_TickFreq);
#else
        Logging.Log("[botw-coop] input: %d/6 controllerhooks geplaatst (beeldtikken)", ok);
#endif
#ifdef COOP_REMOTE_PAD
        Logging.Log("[botw-coop] input: beschermd richten via PAD actief");
#endif
    }

    std::uint64_t LastMinusMs() { return s_MinusMs.load(std::memory_order_relaxed); }

}
