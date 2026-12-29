#include "pvp.hpp"
#include "rune_share.hpp"
#include "arrow_rules.hpp"
#include "pvp_geom.hpp"

#include "anim_state.hpp"
#include "champion_fx.hpp"
#include "clock.hpp"
#include "config.hpp"
#include "cutscene.hpp"
#include "enemy_life.hpp"
#include "game.hpp"
#include "host_wait.hpp"
#include "net_probe.hpp"
#include "notify.hpp"
#include "player_damage.hpp"
#include "players.hpp"
#include "pops.hpp"
#include "remote_actor.hpp"
#include "revive.hpp"
#include "session.hpp"

#include "lib.hpp"
#include <lib/log/logger_mgr.hpp>

#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstring>

/* Meldingen worden bewust afgekapt (balk van max. 46 tekens). */
#pragma GCC diagnostic ignored "-Wformat-truncation"

namespace coop::pvp {

    namespace {

        using geom::CrossesBody;

        /* Codes van anim_state : de slagen staan in pvp_swings.hpp, hier de rest. */
        constexpr std::uint8_t CodeBowCharge = 8, CodeBowShoot = 9, CodeGuardJust = 11, CodeDamageL = 14, CodeDead = 15, CodeGetUp = 16,
                               CodeBackJump = 30;
        static_assert(swings::CutRush == coop::anim_state::ActRush && swings::RideCut == coop::anim_state::ActRideCut
            && swings::RideCutJump == coop::anim_state::ActRideCutJump && swings::RideCutLeft == coop::anim_state::ActRideCutLeft
            && swings::CutJumpLand == coop::anim_state::ActCutLand);
        static_assert(!swings::IsCut(coop::anim_state::ActEquipOn) && !swings::IsCut(coop::anim_state::ActEquipOff)
            && !swings::IsCut(coop::anim_state::ActToss)); /* het wapen pakken, wegbergen of gooien is geen slag */
        constexpr std::uint64_t LongSwingToMs = 1000;

        constexpr std::uint64_t ArrowWatchMs = 5000;  /* recherche des fleches apres un tir */
        constexpr std::uint64_t ArrowLifeMs = 6000;
        constexpr int MaxArrows = 8;

        constexpr float ObjectRange = 9.0f;     /* objets suivis autour du partenaire */
        constexpr float ObjectMinSpeed = 5.0f;  /* m/s : chute libre depuis ~1,3 m */
        constexpr float ObjectRadius = 0.5f;
        constexpr std::uint64_t ObjectCooldownMs = 1500;
        constexpr int MaxObjects = 32;
        constexpr int MaxPouch = 160;

        std::uint32_t NameCrc(const char* s) {
            std::uint32_t crc = 0xffffffffu;
            for (; *s; ++s) {
                crc ^= static_cast<std::uint8_t>(*s);
                for (int k = 0; k < 8; k++)
                    crc = (crc >> 1) ^ (0xedb88320u & (0u - (crc & 1u)));
            }
            return ~crc;
        }

        bool StartsWith(const char* s, const char* p) { return std::strncmp(s, p, std::strlen(p)) == 0; }

        float Dist(const float a[3], const float b[3]) {
            const float dx = a[0] - b[0], dy = a[1] - b[1], dz = a[2] - b[2];
            return std::sqrt(dx * dx + dy * dy + dz * dz);
        }

        /* ---- equipement local (releve toutes les 30 images) ---- */
        coop::game::PouchEntry s_Pouch[MaxPouch];
        struct Equipped {
            int  m_Power = 0;
            char m_Kind = 0;
            char m_Name[48] = {};
        };
        Equipped s_Melee, s_Bow;
        int s_Defence = 0;
        std::uint64_t s_FrameCount = 0;

        int WithBonus(int power, const coop::game::WeaponBonus& b) {
            /* WeaponModifier::AddPower = bit 0 (decompilation zeldaret/botw, actWeapon.h) : valeur ajoutee. */
            if ((b.m_Flags & 1u) != 0 && b.m_Value > 0 && b.m_Value < 1000)
                power += b.m_Value;
            return power;
        }

        void ReadEquipment() {
            const int n = coop::game::ReadPouch(s_Pouch, MaxPouch, (1u << 0) | (1u << 1) | (1u << 3) | (1u << 4) | (1u << 5) | (1u << 6));
            if (n < 0)
                return;
            Equipped melee, bow;
            int defence = 0;
            bool shield = false;
            std::uint8_t held = coop::anim_state::HoldNone; /* soort wapen, ook als de kracht onbekend is : voor de pop */
            for (int i = 0; i < n; i++) {
                const auto& e = s_Pouch[i];
                if (!e.m_Equipped)
                    continue;
                const std::uint32_t h = NameCrc(e.m_Name);
                if (e.m_Type == 3) {
                    shield = true; /* schild : vangt klappen op (BlockedByShield) */
                } else if (e.m_Type == 0 || e.m_Type == 1) {
                    if (e.m_Type == 0)
                        held = std::strncmp(e.m_Name, "Weapon_Lsword_", 14) == 0 ? coop::anim_state::HoldLsword
                            : std::strncmp(e.m_Name, "Weapon_Spear_", 13) == 0 ? coop::anim_state::HoldSpear : coop::anim_state::HoldSword;
                    char kind = 0;
                    const int power = coop::config::WeaponPower(h, kind);
                    Equipped& slot = e.m_Type == 1 ? bow : melee;
                    if (power > 0) {
                        slot.m_Power = WithBonus(power, e.m_Bonus);
                        slot.m_Kind = kind;
                        std::snprintf(slot.m_Name, sizeof(slot.m_Name), "%s", e.m_Name);
                    } else if (e.m_Type == 0) {
                        /* Niet in de lijst (proefversie van het Master Sword, of combat-stats.txt mist) : toch raak, voor het minimum. */
                        slot.m_Power = 1;
                        slot.m_Kind = held == coop::anim_state::HoldLsword ? 'l' : held == coop::anim_state::HoldSpear ? 'p' : 's';
                        std::snprintf(slot.m_Name, sizeof(slot.m_Name), "%s", e.m_Name);
                    }
                } else {
                    std::uint32_t base = 0;
                    const int d = coop::config::ArmorDefence(h, base);
                    if (d > 0)
                        defence += d;
                }
            }
            static int s_Logs = 0;
            if ((melee.m_Power != s_Melee.m_Power || bow.m_Power != s_Bow.m_Power || defence != s_Defence) && s_Logs++ < 30)
                Logging.Log("[botw-coop] elkaar raken : uitrusting %s (%d), boog %s (%d), verdediging %d", melee.m_Name[0] ? melee.m_Name : "-",
                    melee.m_Power, bow.m_Name[0] ? bow.m_Name : "-", bow.m_Power, defence);
            /* Ook de eerste stand melden : g_LocalShield begint op waar, dus wie met een schild begint gaf nooit een regel. */
            static int s_ShieldLogged = -1;
            static int s_ShieldLogs = 0;
            coop::anim_state::g_LocalShield.store(shield, std::memory_order_relaxed);
            if (const int now = shield ? 1 : 0; now != s_ShieldLogged && (s_ShieldLogged = now, s_ShieldLogs++ < 40))
                Logging.Log("[botw-coop] elkaar raken : %s", shield ? "schild uitgerust" : "geen schild");
            coop::anim_state::g_LocalMelee.store(held, std::memory_order_relaxed);
            s_Melee = melee;
            s_Bow = bow;
            s_Defence = defence;
        }

        /* ---- wie kunnen we raken ---- */

        /* Wat we per speler onthouden, ook als zijn pop even weg is. */
        struct Near {
            int m_Id = 0;
            std::uint64_t m_SeenMs = 0;
            float m_Rel[3] = {};              /* plek ten opzichte van Link in het vorige beeld */
            bool m_HasRel = false;
            geom::Pace m_Pace;
            std::uint64_t m_SwingHitMs = 0;   /* al geraakt door deze slag */
            float m_Closest = 1e9f;           /* tijdens deze slag, voor het logboek */
            std::uint64_t m_RamMs = 0;
        };
        Near s_Near[coop::players::Max];

        struct Target {
            int m_Id = 0;
            float m_Feet[3] = {};
            Near* m_Near = nullptr;
        };
        Target s_Targets[1 + coop::pops::Extra];
        int s_TargetCount = 0;

        Near& Remembered(int id, std::uint64_t now) {
            Near* oldest = &s_Near[0];
            for (auto& n : s_Near) {
                if (n.m_Id == id)
                    return n;
                if (n.m_SeenMs < oldest->m_SeenMs)
                    oldest = &n;
            }
            *oldest = Near {};
            oldest->m_Id = id;
            oldest->m_SeenMs = now;
            return *oldest;
        }

        void AddTarget(int id, const float feet[3], const float me[3], std::uint64_t now) {
            if (Dist(me, feet) > 120.0f)
                return;
            Target& t = s_Targets[s_TargetCount++];
            t.m_Id = id;
            std::memcpy(t.m_Feet, feet, sizeof(t.m_Feet));
            t.m_Near = &Remembered(id, now);
            if (now - t.m_Near->m_SeenMs > 500)
                t.m_Near->m_HasRel = false;
            t.m_Near->m_SeenMs = now;
            t.m_Near->m_Pace.Note(feet, now);
        }

        /* Onze maat, en met elkaar raken aan ook de pop van een derde en vierde speler. */
        void FindTargets(const float me[3], bool everyone, std::uint64_t now) {
            s_TargetCount = 0;
            float feet[3];
            if (const int mate = coop::session::g_Remote.Id(); everyone ? coop::pops::PosOf(mate, feet) : coop::remote_actor::PuppetPos(feet))
                AddTarget(mate, feet, me, now);
            int id = 0;
            for (int i = 0; everyone && i < coop::pops::Extra; i++)
                if (coop::pops::At(i, id, feet))
                    AddTarget(id, feet, me, now);
        }

        bool OtherPop() {
            int id = 0;
            float pos[3];
            for (int i = 0; i < coop::pops::Extra; i++)
                if (coop::pops::At(i, id, pos))
                    return true;
            return false;
        }

        /* De ander bewoog dit beeld ten opzichte van Link : nagaan op drie plekken, anders springt een voorbijrijdende speler
           bij weinig beelden per seconde over het wapen heen. */
        template <typename Test>
        bool AlongPath(const Target& t, const float me[3], Test test) {
            if (test(t.m_Feet))
                return true;
            const float rel[3] = { t.m_Feet[0] - me[0], t.m_Feet[1] - me[1], t.m_Feet[2] - me[2] };
            if (!t.m_Near->m_HasRel || Dist(rel, t.m_Near->m_Rel) > 5.0f)
                return false;
            for (const float back : { 0.5f, 1.0f }) {
                float at[3];
                for (int i = 0; i < 3; i++)
                    at[i] = me[i] + rel[i] + (t.m_Near->m_Rel[i] - rel[i]) * back;
                if (test(at))
                    return true;
            }
            return false;
        }

        /* Een muur, rots of boom ertussen ? Borst en hoofd : over een laag muurtje heen kan wel. */
        bool Walled(const float me[3], const float feet[3]) {
            for (const float up : { 1.0f, 1.5f }) {
                const float from[3] = { me[0], me[1] + up, me[2] }, to[3] = { feet[0], feet[1] + up, feet[2] };
                if (!coop::game::WallBetween(from, to))
                    return false;
            }
            static int s_Logs = 0;
            if (s_Logs++ < 20)
                Logging.Log("[botw-coop] elkaar raken : muur ertussen, telt niet");
            return true;
        }

        /* ---- envoi ---- */
        std::uint32_t s_Sent = 0;

        /* level : zwaarte van de reactie (0 licht, 1 middel, 2 neer) ; from : waar de klap vandaan komt. */
        void Send(const Target& to, Kind kind, int amount, const char* what, int level, const float from[3], swings::Element element = swings::NoElement) {
            const bool on = g_FriendlyFire.load(std::memory_order_relaxed);
            if (!Passes(on, kind))
                return;
            coop::pops::Hit(to.m_Id, level, from);
            if (amount < 1)
                amount = 1;
            if (amount > MaxAmount)
                amount = MaxAmount;
            Hit h;
            h.m_Kind = kind;
            h.m_Amount = amount;
            h.m_To = to.m_Id;
            if (kind != Natural) {
                h.m_Level = level;
                h.m_Element = element;
            }
            const bool ok = g_Outgoing.Push(h);
            s_Sent++;
            if (s_Sent <= 60 || s_Sent % 50 == 0)
                Logging.Log("[botw-coop] elkaar raken : %s raakt J%d, aanval %d, zwaarte %d, element %d%s (n.%u)", what, to.m_Id, amount, level,
                    static_cast<int>(element), ok ? "" : " (wachtrij vol)", s_Sent);
        }

        /* ---- coups d'arme ---- */
        std::uint32_t s_SeenActions = 0;
        std::uint64_t s_SwingStartMs = 0;
        std::uint8_t  s_SwingCode = 0;
        bool          s_SwingActive = false;
        float         s_AirY = 0.0f;              /* hoogte van Link bij een slag uit de lucht, en sinds wanneer */
        std::uint64_t s_AirMs = 0;
        bool          s_SwingChecked = false;     /* al nagekeken in het stuk waarin het wapen raakt */
        swings::Element s_SwingElement = swings::NoElement;
        bool          s_SwingCharged = false;     /* lading voor deze slag al bekeken */
        swings::Charge s_Charge;
        std::uint64_t s_ShotMs = 0;
        std::uint64_t s_ParryMs = 0;
        Victim s_Self; /* onze speler als doelwit ; alleen bijgehouden met elkaar raken aan */

        /* Eigen acties sinds het vorige beeld : slagen en schoten (raken), vallen, opstaan, ontwijken en pareren (geraakt worden). */
        void BeginSwing(std::uint8_t code, std::uint64_t now) {
            /* De landing hoort bij de slag uit de lucht : wie al geraakt is, wordt niet nog eens geraakt. */
            if (!(swings::IsLand(code) && swings::IsAir(s_SwingCode) && Within(s_SwingStartMs, now, swings::OpenMaxMs + 1000))) {
                for (auto& n : s_Near) {
                    n.m_SwingHitMs = 0;
                    n.m_Closest = 1e9f;
                }
                s_SwingCharged = false;
                s_SwingElement = swings::NoElement;
            }
            s_SwingStartMs = now;
            s_SwingCode = code;
            s_SwingActive = true;
            s_SwingChecked = false;
        }

        void ReadActions(std::uint64_t now) {
            const std::uint32_t count = coop::anim_state::g_LocalActions.load(std::memory_order_acquire);
            if (count != s_SeenActions) {
                /* Alle acties sinds het vorige beeld : een slag begint soms samen met het trekken van het wapen. */
                for (auto n = coop::anim_state::FirstUnread(s_SeenActions, count, 4); n != count; n++) {
                    const std::uint8_t code = coop::anim_state::g_LocalRing[n % coop::anim_state::ActionRing].load(std::memory_order_relaxed);
                    if (swings::IsCut(code)) {
                        ReadEquipment(); /* net van wapen gewisseld : andere kracht, ander bereik en ander moment */
                        BeginSwing(code, now);
                    } else if (code == CodeBowCharge || code == CodeBowShoot) {
                        s_ShotMs = now;
                    } else if (code == CodeDamageL || code == CodeDead) {
                        s_Self.m_FellMs = now;
                    } else if (code == CodeGetUp) {
                        s_Self.m_UpMs = now;
                    } else if (code == CodeBackJump || code == coop::anim_state::ActStep) {
                        s_Self.m_DodgeMs = now;
                    } else if (code == CodeGuardJust) {
                        s_ParryMs = now;
                    }
                }
                s_SeenActions = count;
            }
        }

        void CheckSwing(const coop::game::PlayerState& st, std::uint64_t now) {
            if (const std::uint64_t bow = g_BowHeldMs.load(std::memory_order_relaxed); bow > s_ShotMs)
                s_ShotMs = bow;
            if (!s_SwingActive)
                return;
            const swings::Swing swing = swings::Of(s_SwingCode, s_Melee.m_Kind);
            const std::uint64_t ms = now - s_SwingStartMs;
            swings::Phase phase = swings::PhaseAt(swing, ms, s_SwingChecked);
            /* Uit de lucht, maar hij hangt al even op dezelfde hoogte : in het water of ergens op beland, zonder landing. */
            if (std::fabs(st.m_Pos[1] - s_AirY) > 0.05f || !s_SwingChecked) {
                s_AirY = st.m_Pos[1];
                s_AirMs = now;
            } else if (swings::IsAir(s_SwingCode) && now - s_AirMs > 250)
                phase = swings::Phase::Over;
            if (s_Melee.m_Power <= 0 || (s_SwingCode == swings::LswordSpin && ms > 500 && coop::anim_state::Shown() != coop::anim_state::Spin))
                phase = swings::Phase::Over;
            if (phase == swings::Phase::Over) {
                s_SwingActive = false;
                /* Voor het logboek : een slag dichtbij iemand die niet raakt. */
                static int s_MissLogs = 0;
                for (const auto& n : s_Near)
                    if (n.m_Id != 0 && n.m_SwingHitMs == 0 && n.m_Closest < 6.0f && s_MissLogs++ < 60)
                        Logging.Log("[botw-coop] elkaar raken : slag %d (%c) mist J%d, dichtste afstand %.2f m", s_SwingCode,
                            s_Melee.m_Kind != 0 ? s_Melee.m_Kind : 's', n.m_Id, static_cast<double>(n.m_Closest));
                return;
            }
            if (phase != swings::Phase::Hits)
                return;
            s_SwingChecked = true;
            float mtx[12];
            coop::game::GetActorMtx(st.m_PlayerActor, mtx);
            const float left[2] = { mtx[0], mtx[8] }, forward[2] = { mtx[2], mtx[10] };
            const bool gust = swings::Blows(s_Melee.m_Name);
            for (int i = 0; i < s_TargetCount; i++) {
                const Target& t = s_Targets[i];
                if (const float d = Dist(st.m_Pos, t.m_Feet); d < t.m_Near->m_Closest)
                    t.m_Near->m_Closest = d;
                /* Blijft hij ronddraaien, dan raakt elke draai opnieuw (26 beelden). */
                if (t.m_Near->m_SwingHitMs != 0 && (s_SwingCode != swings::LswordSpin || now - t.m_Near->m_SwingHitMs < 870))
                    continue;
                if (!AlongPath(t, st.m_Pos, [&](const float* at) {
                        return geom::InArc(st.m_Pos, left, forward, at, swings::Reach(s_Melee.m_Kind), swing.m_Arc)
                            || (gust && geom::InArc(st.m_Pos, left, forward, at, swings::GustReach, swings::GustArc)); })
                    || Walled(st.m_Pos, t.m_Feet))
                    continue;
                if (!s_SwingCharged) {
                    s_SwingCharged = true;
                    s_SwingElement = swings::ElementOf(s_Melee.m_Name);
                    if (s_SwingElement != swings::NoElement && !s_Charge.Take(s_Melee.m_Kind, now))
                        s_SwingElement = swings::NoElement;
                }
                t.m_Near->m_SwingHitMs = now;
                if (gust) {
                    Send(t, Melee, 1, "windvlaag van het Korokblad", 2, st.m_Pos, swings::Wind);
                    continue;
                }
                Send(t, Melee, swings::Strong(s_SwingCode) ? s_Melee.m_Power * 2 : s_Melee.m_Power, s_Melee.m_Name,
                    swings::Level(s_SwingCode, s_Melee.m_Kind), st.m_Pos, s_SwingElement);
            }
        }

        /* Met paard of motor tegen iemand aan. */
        void CheckRam(const coop::game::PlayerState& st, std::uint64_t now) {
            static geom::Pace s_Pace;
            s_Pace.Note(st.m_Pos, now, geom::FrameMaxMs);
            const std::uint8_t state = coop::anim_state::Local();
            const swings::Mount mount = state == coop::anim_state::Horse ? swings::Mount::Horse
                : state == coop::anim_state::Bike || state == coop::anim_state::Wheelie ? swings::Mount::Bike : swings::Mount::None;
            if (mount == swings::Mount::None || s_Pace.Speed() < swings::BikeMin)
                return;
            float mtx[12];
            coop::game::GetActorMtx(st.m_PlayerActor, mtx);
            const float left[2] = { mtx[0], mtx[8] }, forward[2] = { mtx[2], mtx[10] };
            for (int i = 0; i < s_TargetCount; i++) {
                const Target& t = s_Targets[i];
                if (Within(t.m_Near->m_RamMs, now, swings::RamAgainMs)
                    || !AlongPath(t, st.m_Pos, [&](const float* at) { return geom::InFront(st.m_Pos, left, forward, at, swings::FrontLength(mount)); }))
                    continue;
                /* Vanaf 1 m terug, zodat de richting ook klopt als hij al onder de neus zit. */
                const float len = std::sqrt(forward[0] * forward[0] + forward[1] * forward[1]) + 1e-6f;
                const float from[3] = { st.m_Pos[0] - forward[0] / len, st.m_Pos[1], st.m_Pos[2] - forward[1] / len };
                const float closing = geom::Closing(s_Pace, t.m_Near->m_Pace, from, t.m_Feet);
                const int power = swings::RamPower(mount, s_Pace.Speed(), closing);
                if (power <= 0 || Walled(st.m_Pos, t.m_Feet))
                    continue;
                t.m_Near->m_RamMs = now;
                char what[64];
                std::snprintf(what, sizeof(what), "%s (%.1f m/s)", mount == swings::Mount::Horse ? "paard" : "motor", static_cast<double>(closing));
                Send(t, Melee, power, what, 2, from);
            }
        }

        /* Urbosa : het spel start Kago_Lightning op het moment van de ontlading. Raakte de draaiaanval zelf iemand al, dan
           telt dat als deze klap. */
        void CheckLightning(const coop::game::PlayerState& st, std::uint64_t now) {
            static std::uint64_t s_Seen = 0;
            const std::uint64_t at = coop::champion_fx::g_Local[coop::champion_fx::Lightning].load(std::memory_order_relaxed);
            if (at == s_Seen)
                return;
            s_Seen = at;
            if (now - at > 500 || s_Melee.m_Power <= 0)
                return;
            for (int i = 0; i < s_TargetCount; i++) {
                const Target& t = s_Targets[i];
                const float dx = t.m_Feet[0] - st.m_Pos[0], dy = t.m_Feet[1] - st.m_Pos[1], dz = t.m_Feet[2] - st.m_Pos[2];
                if (Within(t.m_Near->m_SwingHitMs, now, LongSwingToMs) || dx * dx + dz * dz > LightningRadius * LightningRadius
                    || std::fabs(dy) > LightningHeight || Walled(st.m_Pos, t.m_Feet))
                    continue;
                t.m_Near->m_SwingHitMs = now;
                Send(t, Melee, s_Melee.m_Power * LightningPower, "bliksem van Urbosa", 2, st.m_Pos, swings::Shock);
            }
        }

        /* ---- fleches ---- */
        struct ArrowTrack {
            std::uintptr_t m_Actor = 0;
            std::uint32_t m_Id = 0;
            float m_Prev[3] = {};
            std::uint64_t m_Since = 0;
            int m_Extra = 0;      /* fleche elementaire : +10 ; bombe : -1 (50 fixe) */
            float m_Closest = 1e9f;
            bool m_Done = false;
            int m_HitId = 0;      /* wie hij vol raakte */
            char m_Name = 0;      /* eerste letter : F, I of E is vuur, ijs of stroom */
            std::uint64_t m_MovedMs = 0; /* laatste beeld waarin de pijl bewoog */
            float m_Origin[3] = {};      /* boog van Link toen de pijl voor het eerst gezien werd */
            int m_Bomb = coop::arrow_rules::BombUnread;  /* bompijl : ontploft, te nat, of nog niet */
            bool m_CheckOrigin = false;  /* eerste stuk (boog -> eerste plek) nog te controleren */
        };
        /* Een pijl die zo lang stil ligt (op de boog gelegd, in de grond, in de koker) geeft zijn plaats op. Speltest
           21-12-2026 : alle 8 plaatsen waren bezet door stilliggende pijlen bij Link, de echte pijl kreeg "geen plaats"
           en vloog door de partner heen. */
        constexpr std::uint64_t ArrowStillMs = 400, ArrowEvictMs = 150;
        ArrowTrack s_Arrows[MaxArrows];

        /* Losgelaten pijlen (stil, of niet van ons) : een tijd niet opnieuw volgen, anders kreeg dezelfde stilliggende
           pijl elk beeld weer een plaats (review 21-12-2026). */
        struct Released {
            std::uintptr_t m_Actor = 0;
            std::uint64_t m_Ms = 0;
        };
        Released s_Released[16];
        unsigned s_ReleasedNext = 0;
        constexpr std::uint64_t ReleasedMs = 3000;

        void Release(std::uintptr_t actor, std::uint64_t now) {
            s_Released[s_ReleasedNext++ % (sizeof(s_Released) / sizeof(s_Released[0]))] = { actor, now };
        }

        bool WasReleased(std::uintptr_t actor, std::uint64_t now) {
            for (const auto& r : s_Released)
                if (r.m_Actor == actor && now - r.m_Ms < ReleasedMs)
                    return true;
            return false;
        }

        /* Hoe lang stil voordat hij zijn plaats kwijt mag : een bompijl die nog kan ontploffen langer. */
        std::uint64_t StillFor(const ArrowTrack& a) {
            return a.m_Extra == -1 && a.m_Bomb != coop::arrow_rules::BombDud ? coop::arrow_rules::BombGoneMs : ArrowEvictMs;
        }

        int ArrowExtra(const char* name) {
            if (std::strcmp(name, "NormalArrow") == 0)
                return 0;
            if (std::strcmp(name, "FireArrow") == 0 || std::strcmp(name, "IceArrow") == 0 || std::strcmp(name, "ElectricArrow") == 0)
                return 10;
            if (std::strcmp(name, "BombArrow_A") == 0)
                return -1;
            if (std::strcmp(name, "AncientArrow") == 0)
                return 100;
            return -2; /* pas une fleche du joueur */
        }

        struct ScanCtx {
            float m_Player[3];
            std::uint64_t m_Now;
        };

        bool OnArrowScan(const coop::game::ActorInfo& info, void* user) {
            if (info.m_Name == nullptr)
                return false;
#ifdef COOP_TEST_ARROWS
            if (std::strstr(info.m_Name, "Arrow") != nullptr) {
                static int s_SeenLogs = 0;
                if (s_SeenLogs++ < 20)
                    Logging.Log("[botw-coop] elkaar raken (test) : %s hash %u op %.1f m", info.m_Name, info.m_HashId,
                        static_cast<double>(Dist(info.m_Pos, static_cast<const ScanCtx*>(user)->m_Player)));
            }
#endif
            if (info.m_HashId != 0)
                return false;
            const int extra = ArrowExtra(info.m_Name);
            if (extra == -2)
                return false;
            const auto* ctx = static_cast<const ScanCtx*>(user);
            /* Bij lage beeldsnelheid (12-20 beelden/s) is een pijl bij het eerste beeld al meters ver : vroeger alleen
               binnen 6 m gezocht, dan kwam hij voorbij de partner pas in beeld (speltest 21-12-2026 : "pijlen gaan
               door hem heen"). Nu tot 40 m, en het stuk vanaf de boog telt mee zodra de pijl beweegt. */
            /* Ver weg alleen vlak na een schot (anders telden pijlen van vijanden mee). */
            const float fromPlayer = Dist(info.m_Pos, ctx->m_Player);
            if (fromPlayer > (ctx->m_Now - s_ShotMs < 400 ? 40.0f : 6.0f) || WasReleased(info.m_Actor, ctx->m_Now))
                return false;
            ArrowTrack* free = nullptr;
            ArrowTrack* stillest = nullptr;
            for (auto& a : s_Arrows) {
                if (a.m_Actor == info.m_Actor)
                    return false;
                if (a.m_Actor == 0 && free == nullptr)
                    free = &a;
                /* Een bompijl die net stil ligt, kan nog ontploffen. */
                if (a.m_Actor != 0 && !a.m_Done && ctx->m_Now - a.m_MovedMs >= StillFor(a) && (stillest == nullptr || a.m_MovedMs < stillest->m_MovedMs))
                    stillest = &a;
            }
            /* Vol : de pijl die het langst stil ligt maakt plaats (een stilliggende pijl kan geen treffer worden). */
            if (free == nullptr && stillest != nullptr) {
                Release(stillest->m_Actor, ctx->m_Now);
                free = stillest;
            }
            static int s_TrackLogs = 0, s_FullLogs = 0;
            if (free != nullptr && s_TrackLogs++ < 30)
                Logging.Log("[botw-coop] elkaar raken : pijl %s gevolgd in (%.1f, %.1f, %.1f)", info.m_Name, static_cast<double>(info.m_Pos[0]),
                    static_cast<double>(info.m_Pos[1]), static_cast<double>(info.m_Pos[2]));
            else if (free == nullptr && s_FullLogs++ < 10)
                Logging.Log("[botw-coop] elkaar raken : pijl %s niet gevolgd (geen plaats)", info.m_Name);
            if (free != nullptr) {
                free->m_Actor = info.m_Actor;
                free->m_Id = coop::game::GetActorId(info.m_Actor);
                std::memcpy(free->m_Prev, info.m_Pos, sizeof(free->m_Prev));
                free->m_Since = ctx->m_Now;
                free->m_Extra = extra;
                free->m_Done = false;
                free->m_HitId = 0;
                free->m_Bomb = coop::arrow_rules::BombUnread;
                free->m_Name = info.m_Name[0];
                free->m_Closest = 1e9f;
                free->m_MovedMs = ctx->m_Now;
                free->m_Origin[0] = ctx->m_Player[0];
                free->m_Origin[1] = ctx->m_Player[1] + 1.3f;
                free->m_Origin[2] = ctx->m_Player[2];
                /* Alleen een pijl die net na het schot verschijnt kan van de boog komen (oude pijlen in de grond niet). */
                free->m_CheckOrigin = fromPlayer > 2.5f && ctx->m_Now - s_ShotMs < 600;
            }
            return false;
        }

        swings::Element ArrowElement(const ArrowTrack& a) {
            return a.m_Extra != 10 ? swings::NoElement : a.m_Name == 'F' ? swings::Fire : a.m_Name == 'I' ? swings::Ice : swings::Shock;
        }

        /* Onze bompijl is net ontploft : de kopie bij de partner is alleen beeld (arrows.cpp), dus de klap van dichtbij komt
           hiervandaan. Niet als hij hem al vol raakte, achter een muur, of als de pijl alleen van de boog verdween. */
        void CheckBlast(const ArrowTrack& a, const coop::game::PlayerState& st) {
            if (a.m_Extra != -1 || a.m_MovedMs == a.m_Since || Dist(a.m_Prev, st.m_Pos) < 2.5f)
                return;
            for (int i = 0; i < s_TargetCount; i++) {
                const Target& t = s_Targets[i];
                const float* feet = t.m_Feet;
                const float lo[3] = { feet[0], feet[1] + geom::BodyLow, feet[2] }, hi[3] = { feet[0], feet[1] + geom::BodyHigh, feet[2] };
                const float d = geom::SegmentDistance(a.m_Prev, a.m_Prev, lo, hi);
                if (a.m_HitId == t.m_Id || d > BlastRadius)
                    continue;
                /* De straal begint iets boven de plek van de pijl : die steekt vaak in de grond. */
                const float from[3] = { a.m_Prev[0], a.m_Prev[1] + 0.4f, a.m_Prev[2] };
                if (coop::game::WallBetween(from, hi) && coop::game::WallBetween(from, lo))
                    continue;
                Send(t, Arrow, BombArrowAttack, "ontploffing van de bompijl", d <= BlastHeavy ? 2 : 1, a.m_Prev);
            }
        }

        void CheckArrows(const coop::game::PlayerState& st, std::uint64_t now) {
            static std::uint64_t s_LastMs = 0;
            const bool steady = now - s_LastMs < 500; /* niet net geladen : dan zijn alle pijlen weg zonder ontploffing */
            s_LastMs = now;
            if (s_ShotMs != 0 && now - s_ShotMs < ArrowWatchMs) {
                ScanCtx ctx { { st.m_Pos[0], st.m_Pos[1], st.m_Pos[2] }, now };
#ifdef COOP_TEST_ARROWS
                coop::game::ForEachListedActor(OnArrowScan, &ctx);
#else
                coop::game::ForEachNamedActor([](const char* name) { return ArrowExtra(name) != -2; }, OnArrowScan, &ctx);
#endif
            }
            for (auto& a : s_Arrows) {
                if (a.m_Actor == 0)
                    continue;
                if (now - a.m_Since > ArrowLifeMs || !coop::game::IsSameActor(a.m_Actor, a.m_Id) || coop::game::GetActorState(a.m_Actor) == 3) {
                    static int s_EndLogs = 0;
                    if (a.m_Closest < 5.0f && s_EndLogs++ < 30)
                        Logging.Log("[botw-coop] elkaar raken : pijl klaar, %s, dichtst bij het lichaam %.2f m", a.m_Done ? "raak" : "mis",
                            static_cast<double>(a.m_Closest));
                    /* Opgeraapt, te nat of te laat : geen ontploffing. */
                    if (steady && now - a.m_Since <= ArrowLifeMs
                        && coop::arrow_rules::BlastWhenGone(static_cast<coop::arrow_rules::BombLook>(a.m_Bomb), now - a.m_MovedMs))
                        CheckBlast(a, st);
                    a = ArrowTrack {};
                    continue;
                }
                float pos[3];
                coop::game::GetActorPos(a.m_Actor, pos);
                if (const int look = a.m_Extra == -1 ? coop::game::GetBombArrowLook(a.m_Actor) : -1; look >= 0)
                    a.m_Bomb = look;
                const bool dud = a.m_Bomb == coop::arrow_rules::BombDud, exploded = a.m_Bomb == coop::arrow_rules::BombExploded;
                if (Dist(pos, a.m_Prev) > 0.02f) {
                    /* Eerste beweging : een pijl van ons vliegt van Link weg. Een pijl die naar ons toe of opzij
                       vliegt is van een vijand (of van de partner) : loslaten. */
                    if (a.m_MovedMs == a.m_Since && Dist(a.m_Prev, a.m_Origin) > 2.0f) {
                        const float mv[3] = { pos[0] - a.m_Prev[0], pos[1] - a.m_Prev[1], pos[2] - a.m_Prev[2] };
                        const float out[3] = { a.m_Prev[0] - a.m_Origin[0], a.m_Prev[1] - a.m_Origin[1], a.m_Prev[2] - a.m_Origin[2] };
                        const float dot = mv[0] * out[0] + mv[1] * out[1] + mv[2] * out[2];
                        const float len = std::sqrt((mv[0] * mv[0] + mv[1] * mv[1] + mv[2] * mv[2]) * (out[0] * out[0] + out[1] * out[1] + out[2] * out[2]));
                        if (len > 1e-6f && dot < 0.5f * len) {
                            static int s_ForeignLogs = 0;
                            if (s_ForeignLogs++ < 10)
                                Logging.Log("[botw-coop] elkaar raken : pijl vliegt niet van Link weg (%.2f), niet van ons", static_cast<double>(dot / len));
                            Release(a.m_Actor, now);
                            a = ArrowTrack {};
                            continue;
                        }
                    }
                    a.m_MovedMs = now;
                    /* Vliegt : het stuk boog -> eerste plek ook meetellen, als de pijl van ons weg vliegt. */
                    if (a.m_CheckOrigin && Dist(pos, a.m_Origin) > Dist(a.m_Prev, a.m_Origin)) {
                        std::memcpy(a.m_Prev, a.m_Origin, sizeof(a.m_Prev));
                    }
                    a.m_CheckOrigin = false;
                } else if (a.m_CheckOrigin && now - a.m_Since > 300)
                    a.m_CheckOrigin = false;
                else if (!exploded && now - a.m_MovedMs > (StillFor(a) > ArrowStillMs ? StillFor(a) : ArrowStillMs) && Dist(pos, st.m_Pos) > 2.5f) {
                    /* Ligt stil, niet op de boog (die pijl blijft gevolgd tot hij vertrekt) : plaats vrij. */
                    static int s_StillLogs = 0;
                    if (s_StillLogs++ < 30)
                        Logging.Log("[botw-coop] elkaar raken : pijl ligt stil op %.1f m van Link, %s, dichtst bij het lichaam %.2f m",
                            static_cast<double>(Dist(pos, st.m_Pos)), a.m_Done ? "raak" : "mis", static_cast<double>(a.m_Closest));
                    /* Alleen als we niet kunnen lezen of hij ontplofte (proef 25-12-2026 : speler op 2 m kreeg niets). */
                    if (steady && a.m_Bomb == coop::arrow_rules::BombUnread)
                        CheckBlast(a, st);
                    Release(a.m_Actor, now);
                    a = ArrowTrack {};
                    continue;
                }
                /* De eerste op zijn weg vangt hem. */
                const Target* hit = nullptr;
                for (int i = 0; i < s_TargetCount; i++) {
                    const Target& t = s_Targets[i];
                    const float lo[3] = { t.m_Feet[0], t.m_Feet[1] + geom::BodyLow, t.m_Feet[2] };
                    const float hi[3] = { t.m_Feet[0], t.m_Feet[1] + geom::BodyHigh, t.m_Feet[2] };
                    const float d = geom::SegmentDistance(a.m_Prev, pos, lo, hi);
                    if (d < a.m_Closest)
                        a.m_Closest = d;
                    if (CrossesBody(a.m_Prev, pos, t.m_Feet, geom::ArrowExtra)
                        && (hit == nullptr || Dist(a.m_Prev, t.m_Feet) < Dist(a.m_Prev, hit->m_Feet)))
                        hit = &t;
                }
                if (!a.m_Done && hit != nullptr) {
                    a.m_Done = true;
                    a.m_HitId = hit->m_Id;
                    /* Een te natte bompijl raakt als een gewone pijl. */
                    const bool bomb = a.m_Extra == -1 && !dud;
                    int amount = bomb ? BombArrowAttack : s_Bow.m_Power + (a.m_Extra > 0 ? a.m_Extra : 0);
                    if (amount <= 0)
                        amount = 1;
                    Send(*hit, Arrow, amount, bomb ? "bompijl" : s_Bow.m_Name[0] ? s_Bow.m_Name : "pijl", bomb ? 2 : 0,
                        a.m_Prev, ArrowElement(a));
                    /* Raak : de pijl weghalen, anders vloog hij door de partner heen (de pop heeft geen lichaam dat hem tegenhoudt ;
                       gebruiker 21-12-2026 : "de pijlen gaan er doorheen"). Een bompijl niet : die moet nog ontploffen. */
                    if (!bomb) {
                        const bool gone = coop::game::DeleteActor(a.m_Actor);
                        static int s_GoneLogs = 0;
                        if (s_GoneLogs++ < 10)
                            Logging.Log("[botw-coop] elkaar raken : pijl na de treffer %s", gone ? "weggehaald" : "NIET weggehaald");
                    }
                }
                std::memcpy(a.m_Prev, pos, sizeof(pos));
                /* Het spel laat hem nu ontploffen : een keer tellen, daarna niet meer volgen. */
                if (exploded) {
                    static int s_BlastLogs = 0;
                    if (s_BlastLogs++ < 20)
                        Logging.Log("[botw-coop] elkaar raken : bompijl ontploft op %.1f m van Link", static_cast<double>(Dist(pos, st.m_Pos)));
                    if (steady)
                        CheckBlast(a, st);
                    Release(a.m_Actor, now);
                    a = ArrowTrack {};
                }
            }
        }

        /* ---- objets ---- */
        struct ObjTrack {
            std::uintptr_t m_Actor = 0;
            std::uint32_t m_HashId = 0;
            float m_Prev[3] = {};
            std::uint64_t m_PrevMs = 0;
            std::uint64_t m_SeenMs = 0;
            std::uint64_t m_CooldownUntil = 0;
            float m_Mass = 1.0f;
            int m_WeaponPower = 0;  /* arme jetee : 2 x puissance */
        };
        ObjTrack s_Objects[MaxObjects];

        /* Masse relative d'un objet qu'on peut lancer, lacher ou projeter ; 0 : pas un projectile. */
        float ObjectMass(const char* n, int& weaponPower) {
            weaponPower = 0;
            if (StartsWith(n, "Weapon_")) {
                char kind = 0;
                weaponPower = coop::config::WeaponPower(NameCrc(n), kind);
                return weaponPower > 0 && kind != 'b' ? 1.0f : 0.0f;
            }
            if (StartsWith(n, "Obj_BoxIron") || std::strstr(n, "IronBall") != nullptr || std::strstr(n, "Iron") != nullptr)
                return 2.0f;
            if (StartsWith(n, "Obj_LiftRock") || StartsWith(n, "Obj_RockBroken") || std::strstr(n, "StoneBall") != nullptr
                || std::strcmp(n, "RockRollA") == 0 || std::strcmp(n, "AncientBall") == 0)
                return 1.5f;
            if (std::strstr(n, "Barrel") != nullptr || std::strstr(n, "Kibako") != nullptr)
                return 0.7f;
            if (StartsWith(n, "FldObj_") || StartsWith(n, "DgnObj_"))
                return 1.0f;
            return 0.0f;
        }

        struct ObjCtx {
            float m_Player[3];
            std::uint64_t m_Now;
        };

        void ObjectHit(const Target& to, ObjTrack& t, const char* name, float speed, const ObjCtx& ctx) {
            if (ctx.m_Now < t.m_CooldownUntil || coop::enemy_life::IsFollowingPartner(t.m_HashId)
                || coop::rune_share::Owns(t.m_HashId)) /* de getroffen speler rekent dit zelf (rune_share.cpp, CheckImpact) */
                return;
            const bool weapon = t.m_WeaponPower > 0;
            /* Het wapen in de hand of op de rug van een pop is niet gegooid. */
            if (weapon && (!g_FriendlyFire.load(std::memory_order_relaxed) || coop::pops::Claimed(t.m_Actor, nullptr)))
                return;
            /* Nog in de hand (wapen) of boven het hoofd gedragen (steen, kist) : geen worp, ook niet als de spelers door
               elkaar heen lopen. */
            if (Dist(t.m_Prev, ctx.m_Player) < (weapon ? 1.6f : 2.6f))
                return;
            t.m_CooldownUntil = ctx.m_Now + ObjectCooldownMs;
            const int amount = weapon ? t.m_WeaponPower * 2 : static_cast<int>(speed * t.m_Mass + 0.5f);
            char what[64];
            std::snprintf(what, sizeof(what), "%s (%.1f m/s)", name, static_cast<double>(speed));
            Send(to, weapon ? Thrown : Natural, amount, what, amount >= 40 ? 2 : 1, t.m_Prev, weapon ? swings::ElementOf(name) : swings::NoElement);
        }

        bool OnObjectScan(const coop::game::ActorInfo& info, void* user) {
            if (info.m_Name == nullptr)
                return false;
            const auto* ctx = static_cast<const ObjCtx*>(user);
            bool near = false;
            for (int i = 0; i < s_TargetCount; i++)
                near = near || Dist(info.m_Pos, s_Targets[i].m_Feet) <= ObjectRange;
            if (!near)
                return false;
            ObjTrack* t = nullptr;
            ObjTrack* free = nullptr;
            for (auto& o : s_Objects) {
                if (o.m_Actor == info.m_Actor) {
                    t = &o;
                    break;
                }
                if (free == nullptr && (o.m_Actor == 0 || ctx->m_Now - o.m_SeenMs > 1000))
                    free = &o;
            }
            if (t == nullptr) {
                int weaponPower = 0;
                const float mass = ObjectMass(info.m_Name, weaponPower);
                if (mass <= 0.0f || free == nullptr)
                    return false;
                *free = ObjTrack {};
                free->m_Actor = info.m_Actor;
                free->m_HashId = info.m_HashId;
                free->m_Mass = mass;
                free->m_WeaponPower = weaponPower;
                std::memcpy(free->m_Prev, info.m_Pos, sizeof(free->m_Prev));
                free->m_PrevMs = free->m_SeenMs = ctx->m_Now;
                return false;
            }
            const std::uint64_t dt = ctx->m_Now - t->m_PrevMs;
            if (dt >= 10 && dt <= 250) {
                const float d = Dist(info.m_Pos, t->m_Prev);
                const float speed = d * 1000.0f / static_cast<float>(dt);
                /* Il doit entrer dans le corps : deja dedans a la mesure precedente (objet tenu, pose contre lui), il ne
                   compte pas. */
                for (int i = 0; i < s_TargetCount && speed >= ObjectMinSpeed && speed < 120.0f; i++)
                    if (!CrossesBody(t->m_Prev, t->m_Prev, s_Targets[i].m_Feet, ObjectRadius)
                        && CrossesBody(t->m_Prev, info.m_Pos, s_Targets[i].m_Feet, ObjectRadius))
                        ObjectHit(s_Targets[i], *t, info.m_Name, speed, *ctx);
            }
            std::memcpy(t->m_Prev, info.m_Pos, sizeof(t->m_Prev));
            t->m_PrevMs = t->m_SeenMs = ctx->m_Now;
            return false;
        }

        /* ---- reception ---- */
        std::uint32_t s_Received = 0;
        std::uint32_t s_Blocked = 0;

        /* Schild omhoog en de aanvaller voor ons (binnen ~70 graden) : een slag of pijl wordt opgevangen, zoals in het
           spel. Een steen of kist (soort 4) niet. */
        /* Waar staat de aanvaller ? Zijn laatste pose (de pop kan net verborgen of nog niet gemaakt zijn), zijn pop, of zijn plek. */
        bool AttackerPos(int id, float (&from)[3]) {
            if (id == coop::session::g_Remote.Id()) {
                coop::session::Sample prev, last;
                std::uint64_t updates = 0;
                if (coop::session::g_Remote.Snapshot(prev, last, updates)) {
                    from[0] = last.m_Mtx[3], from[1] = last.m_Mtx[7], from[2] = last.m_Mtx[11];
                    return true;
                }
                return coop::remote_actor::PuppetPos(from);
            }
            return coop::pops::PosOf(id, from) || coop::players::PosIn(id, coop::game::ReadLoadedStage().m_Key, coop::clock::NowMs(), from);
        }

        bool BlockedByShield(const Hit& h) {
            /* Alleen echt in de schildhouding : niet tijdens klimmen/zwemmen/vallen (Local() is dan geen Guard), en niet
               tijdens een eigen slag of met de boog gespannen (het spel laat het schild dan zakken ; review 21-12-2026). */
            const std::uint64_t now = coop::clock::NowMs();
            const bool parry = Within(s_ParryMs, now, 400); /* schildstoot : vangt de klap ook op */
            if (h.m_Kind >= Natural || (!parry && coop::anim_state::Local() != coop::anim_state::Guard))
                return false;
            /* Schild van Daruk : het spel vangt de klap zelf op en haalt een lading weg (player_damage.cpp, Inject). */
            if (coop::champion_fx::g_LocalShield.load(std::memory_order_relaxed) != 0)
                return false;
            if (parry) {
            } else if (now - s_SwingStartMs < LongSwingToMs || now - g_BowHeldMs.load(std::memory_order_relaxed) < 300)
                return false;
            coop::game::PlayerState st;
            if (!coop::game::ReadPlayer(st) || st.m_PlayerActor == 0)
                return false;
            float from[3];
            if (!AttackerPos(h.m_From, from))
                return true; /* aanvaller onbekend : het schild is omhoog, opgevangen */
            float mtx[12];
            coop::game::GetActorMtx(st.m_PlayerActor, mtx);
            const float dx = from[0] - mtx[3], dz = from[2] - mtx[11];
            const float len = std::sqrt(dx * dx + dz * dz);
            const float fl = std::sqrt(mtx[2] * mtx[2] + mtx[10] * mtx[10]);
            if (len < 0.05f || fl < 0.05f)
                return true; /* recht op elkaar : opgevangen */
            const float cosA = (dx * mtx[2] + dz * mtx[10]) / (len * fl);
            /* Voorkant van Link (binnen ~85 graden) ; 70 graden ving een klap schuin van voren niet op (speltest). */
            static int s_SideLogs = 0;
            if (cosA <= 0.08f && s_SideLogs++ < 30)
                Logging.Log("[botw-coop] elkaar raken : schild omhoog maar klap van opzij/achter (cos %.2f)", static_cast<double>(cosA));
            return cosA > 0.08f;
        }

        /* Elk beeld met elkaar raken aan, ook als de partner ver weg is : wat pvp_rules.hpp over onze speler moet weten. */
        void NoteSelf(bool ready, std::uint64_t now) {
            static float s_Pos[3] = {};
            /* Net aangezet, geladen of na een filmpje : slagen, schoten en vallen van daarvoor tellen niet alsnog als nu. */
            if (!ready || s_Self.m_ReadyMs == 0) {
                s_SeenActions = coop::anim_state::g_LocalActions.load(std::memory_order_acquire);
                s_SwingActive = false;
            }
            if (!ready) {
                s_Self.m_ReadyMs = 0;
                return;
            }
            ReadActions(now);
            coop::game::PlayerState st;
            if (!coop::game::ReadPlayer(st) || st.m_PlayerActor == 0)
                return;
            if (s_Self.m_ReadyMs == 0 || Dist(st.m_Pos, s_Pos) > 30.0f) /* geladen, of verplaatst door een teleport */
                s_Self.m_ReadyMs = now;
            std::memcpy(s_Pos, st.m_Pos, sizeof(s_Pos));
            s_Self.m_RevivedMs = coop::revive::g_LastReviveCallMs.load(std::memory_order_relaxed);
            s_Self.m_Running = coop::player_damage::Running();
            s_Self.m_HostAway = coop::host_wait::Waiting();
        }

        /* Laatste slag per aanvaller : twee spelers die tegelijk slaan zijn twee klappen (het spel zelf laat er dan een tellen als
           Link nog knippert van de eerste). */
        struct HitBy {
            int m_From = 0;
            std::uint64_t m_Ms = 0;
        };
        HitBy& LastHitBy(int from) {
            static HitBy s_By[coop::players::Max];
            HitBy* oldest = &s_By[0];
            for (auto& b : s_By) {
                if (b.m_From == from)
                    return b;
                if (b.m_Ms < oldest->m_Ms)
                    oldest = &b;
            }
            *oldest = { from, 0 };
            return *oldest;
        }

        /* Wie gaf de klap waar we aan dood kunnen gaan : is het leven even later echt 0, dan staat zijn naam op het scherm. */
        int s_KillerId = 0;
        std::uint64_t s_KillerMs = 0;

        void TellKiller(std::uint64_t now) {
            if (s_KillerId == 0)
                return;
            int life = -1, maxLife = -1;
            std::uintptr_t lifePtr = 0;
            if (!coop::game::GetPlayerLife(life, maxLife, lifePtr) || life > 0) {
                if (now - s_KillerMs > 1000)
                    s_KillerId = 0;
                return;
            }
            char msg[96];
            const char* color = coop::players::Many() ? coop::players::ColorName(coop::players::g_Table.NumberOf(s_KillerId), coop::config::g_English) : "";
            std::snprintf(msg, sizeof(msg), coop::config::Tr("Verslagen door %s%s%s%s", "Defeated by %s%s%s%s"),
                coop::net_probe::ShortName(s_KillerId, 20).c, *color ? " (" : "", color, *color ? ")" : "");
            coop::notify::Post(msg);
            s_KillerId = 0;
        }

        void ApplyHit(const Hit& h, bool on) {
            int life = -1, maxLife = -1;
            std::uintptr_t lifePtr = 0;
            if (!coop::game::GetPlayerLife(life, maxLife, lifePtr) || lifePtr == 0)
                return;
            s_Self.m_Alive = life > 0;
            HitBy& by = LastHitBy(h.m_From);
            s_Self.m_HitMs = by.m_Ms;
            if (const Verdict v = Judge(on, h.m_Kind, s_Self, coop::clock::NowMs()); v != Verdict::Hit) {
                static int s_IgnoredLogs = 0;
                if (s_IgnoredLogs++ < 60)
                    Logging.Log("[botw-coop] elkaar raken : treffer van J%d (soort %d, aanval %d) telt niet : %s", h.m_From, h.m_Kind,
                        h.m_Amount, Reasons[static_cast<int>(v)]);
                return;
            }
            if (BlockedByShield(h)) {
                /* De partner ziet onze pop de klap op het schild opvangen (ACT 17). */
                coop::anim_state::NoteLocalAction(coop::anim_state::ActGuardHit);
                s_Blocked++;
                if (s_Blocked <= 40 || s_Blocked % 50 == 0)
                    Logging.Log("[botw-coop] elkaar raken : klap van J%d (soort %d) opgevangen met het schild, geen schade (n.%u)",
                        h.m_From, h.m_Kind, s_Blocked);
                return;
            }
            const bool wind = h.m_Element == swings::Wind;
            const int damage = wind ? 0 : Damage(h.m_Amount, s_Defence);
            /* Leven 0 : het spel ziet dat zelf bij de volgende controle (main+0xca93e8, vie <= 0) en speelt de gewone dood
               (fee, Grace van Mipha, de partner of Game Over). */
            const int after = life - damage < 0 ? 0 : life - damage;
            /* Eerst als echte klap via het spel (reactie, leven, onkwetsbaarheidstijd) ; lukt dat niet, dan het
               leven direct zoals voorheen. Bij het spel is "after" een schatting (i-frames kunnen de klap weigeren). */
            float from[3];
            const bool viaGame = coop::player_damage::ApplyReaction(wind ? 1 : damage, h.m_Kind, AttackerPos(h.m_From, from) ? from : nullptr, h.m_Level, h.m_Element);
            if (!viaGame && h.m_Kind != Natural) {
                Logging.Log("[botw-coop] elkaar raken : treffer van J%d vervallen, het spel nam hem niet aan", h.m_From);
                return;
            }
            if (!viaGame)
                *reinterpret_cast<int*>(lifePtr) = after;
            if (h.m_Kind == Melee)
                by.m_Ms = coop::clock::NowMs();
            if (after == 0 && !wind && h.m_Kind != Natural) {
                s_KillerId = h.m_From;
                s_KillerMs = coop::clock::NowMs();
            }
            s_Received++;
            if (viaGame && coop::champion_fx::g_LocalShield.load(std::memory_order_relaxed) != 0) {
                if (s_Received <= 60 || s_Received % 50 == 0)
                    Logging.Log("[botw-coop] elkaar raken : klap van J%d (soort %d) gaat naar het schild van Daruk (n.%u)", h.m_From, h.m_Kind, s_Received);
            } else if (s_Received <= 60 || s_Received % 50 == 0)
                Logging.Log("[botw-coop] elkaar raken : geraakt door J%d (soort %d), aanval %d - verdediging %d = %d kwart, leven %d -> %d (n.%u)",
                    h.m_From, h.m_Kind, h.m_Amount, s_Defence, damage, life, after, s_Received);
        }

    }

    void OnFrame() {
        s_FrameCount++;
        const bool on = g_FriendlyFire.load(std::memory_order_relaxed);
        /* Met elkaar raken aan telt ook wie niet onze maat is : die kan in een menu of laadscherm zitten. */
        const bool ready = coop::game::IsWorldReady() && !coop::cutscene::IsEventActive()
            && (coop::session::g_Remote.IsActive() || (on && OtherPop()));
        if (ready && s_FrameCount % 30 == 1)
            ReadEquipment();
        const std::uint64_t now = coop::clock::NowMs();
        if (on)
            NoteSelf(ready, now);
        else
            s_Self.m_ReadyMs = 0;

        if (on)
            TellKiller(now);
        Hit in;
        while (g_Incoming.Pop(in))
            if (ready)
                ApplyHit(in, on);
        if (!ready)
            return;

        coop::game::PlayerState st;
        if (!coop::game::ReadPlayer(st) || st.m_PlayerActor == 0)
            return;
        FindTargets(st.m_Pos, on, now);
        if (s_TargetCount == 0)
            return;
        if (on) {
            CheckLightning(st, now);
            CheckSwing(st, now);
            CheckRam(st, now);
            CheckArrows(st, now);
            for (int i = 0; i < s_TargetCount; i++) {
                Near& n = *s_Targets[i].m_Near;
                for (int k = 0; k < 3; k++)
                    n.m_Rel[k] = s_Targets[i].m_Feet[k] - st.m_Pos[k];
                n.m_HasRel = true;
            }
        }
        /* Wie verder dan 60 m weg is telt voor voorwerpen niet mee. */
        int close = 0;
        for (int i = 0; i < s_TargetCount; i++)
            if (Dist(st.m_Pos, s_Targets[i].m_Feet) < 60.0f)
                s_Targets[close++] = s_Targets[i];
        s_TargetCount = close;
        if (s_FrameCount % 2 == 0 && s_TargetCount > 0) {
            ObjCtx ctx { { st.m_Pos[0], st.m_Pos[1], st.m_Pos[2] }, now };
            coop::game::ForEachNamedActor([](const char* name) {
                int power = 0; /* de kracht van een wapen komt uit een tabel : daarover hier nog geen oordeel */
                return StartsWith(name, "Weapon_") || ObjectMass(name, power) > 0.0f;
            }, OnObjectScan, &ctx);
        }
    }

}
