#include "pop_lines.hpp"

#include "anim_state.hpp"
#include "champion_fx.hpp"
#include "clock.hpp"
#include "gear.hpp"
#include "horse.hpp"
#include "pops.hpp"
#include "puppet_look.hpp"
#include "session.hpp"
#include "shock.hpp"
#include "status.hpp"
#include "vehicle.hpp"
#include "weapons.hpp"

#include "lib.hpp"
#include <lib/log/logger_mgr.hpp>

#include <cstdio>

namespace coop::pop_lines {

    bool ReadPlace(const char* line, Place& out) {
        float* m = out.m_Mtx;
        int end = 0;
        return std::sscanf(line, "MTX %d %f %f %f %f %f %f %f %f %f %f %f %f %u %63s %n", &out.m_Id,
                   &m[0], &m[1], &m[2], &m[3], &m[4], &m[5], &m[6], &m[7], &m[8], &m[9], &m[10], &m[11], &out.m_Anim,
                   out.m_Stage, &end) == 15 && line[end] == '\0' && out.m_Id > 0 && IsStageKey(out.m_Stage) && SaneMtx(m, 100000.0f);
    }

    bool ReceiveSentAt(const char* line) {
        int id = 0;
        unsigned ms = 0;
        if (std::strncmp(line, "PT ", 3) != 0)
            return false;
        if (std::sscanf(line, "PT %d %u", &id, &ms) == 2)
            coop::session::g_Remote.SentAt(ms);
        return true;
    }

    void SetPlace(const Place& p, std::uint64_t now) {
        coop::anim_state::g_Remote.store(p.m_Anim < coop::anim_state::Count ? static_cast<std::uint8_t>(p.m_Anim) : 0);
        if (p.m_Anim >= coop::anim_state::Count) {
            char what[32];
            std::snprintf(what, sizeof(what), "stand %u", p.m_Anim);
            coop::anim_state::NotePartnerMissing(what);
        }
        coop::session::g_Remote.Push(p.m_Id, p.m_Mtx, p.m_Stage, now);
    }

    bool Receive(const char* line, bool live) {
        int id = 0;
        if (unsigned g0 = 0, g1 = 0, g2 = 0; std::sscanf(line, "GEAR %d %x %x %x", &id, &g0, &g1, &g2) == 4) {
            /* Armure du partenaire : CRC32 des noms de pieces, 0 = rien (gear.hpp). */
            coop::gear::g_Remote[0].store(g0);
            coop::gear::g_Remote[1].store(g1);
            coop::gear::g_Remote[2].store(g2);
        } else if (std::strncmp(line, "WPN ", 4) == 0) {
            /* Objet porte par le partenaire : emplacement, CRC32 du nom, matrice 3x4 dans son repere (weapons.hpp). */
            int slot = -1;
            unsigned crc = 0;
            coop::weapons::Pose p;
            float* o = p.m_Rel;
            int hand = 0; /* ontbreekt bij een ouder module */
            int fire = 0; /* ontbreekt als het niet brandt */
            if (std::sscanf(line, "WPN %d %d %x %f %f %f %f %f %f %f %f %f %f %f %f %d %d", &id, &slot, &crc,
                    &o[0], &o[1], &o[2], &o[3], &o[4], &o[5], &o[6], &o[7], &o[8], &o[9], &o[10], &o[11], &hand, &fire) >= 15
                && slot >= 0 && slot < coop::weapons::Slots && SaneMtx(o, 1000.0f)) {
                p.m_Crc = crc;
                p.m_Hand = hand >= 1 && hand <= 3 ? static_cast<std::uint8_t>(hand) : 0;
                p.m_Fire = fire == 1 || fire == 2 ? static_cast<std::uint8_t>(fire) : 0;
                if (p.m_Fire != 0)
                    coop::weapons::g_RemoteFireAt[slot].store(coop::clock::NowMs(), std::memory_order_relaxed);
                coop::weapons::g_Remote[slot].Write(p);
            }
        } else if (std::strncmp(line, "VEH ", 4) == 0) {
            /* Voertuig onder de partner : soort, matrix 3x4 in zijn referentiekader (vehicle.hpp). */
            coop::vehicle::Pose p;
            float* o = p.m_Rel;
            unsigned kind = 0;
            if (std::sscanf(line, "VEH %d %x %f %f %f %f %f %f %f %f %f %f %f %f", &id, &kind,
                    &o[0], &o[1], &o[2], &o[3], &o[4], &o[5], &o[6], &o[7], &o[8], &o[9], &o[10], &o[11]) == 14
                && kind < coop::vehicle::KindCount && (kind == 0 || SaneMtx(o, 10.0f))) {
                p.m_Kind = kind;
                coop::vehicle::g_Remote.Store(p);
            }
        } else if (std::strncmp(line, "VPRK ", 5) == 0) {
            /* Geparkeerde motor van de partner : soort, matrix 3x4 in de wereld, scene (vehicle.hpp). */
            coop::vehicle::Parked p;
            float* o = p.m_Mtx;
            char sourceStage[64];
            int end = 0;
            if (std::sscanf(line, "VPRK %d %x %f %f %f %f %f %f %f %f %f %f %f %f %63s %n", &id, &p.m_Kind,
                    &o[0], &o[1], &o[2], &o[3], &o[4], &o[5], &o[6], &o[7], &o[8], &o[9], &o[10], &o[11], sourceStage, &end) == 15
                && line[end] == '\0' && live && p.m_Kind <= coop::vehicle::Bike && SaneMtx(o, 20000.0f)
                && (p.m_Scope = ScopeFromPeer(id, sourceStage)).m_PeerTrack != 0) {
                p.m_TimeMs = coop::clock::NowMs();
                coop::vehicle::g_RemoteParked.Store(p);
            }
        } else if (std::strncmp(line, "HORS ", 5) == 0) {
            /* Paard onder de partner : lijf, vacht, manen, zadel, teugels en matrix (horse.hpp). */
            coop::horse::Pose p;
            float* o = p.m_Rel;
            unsigned v[5] = {};
            if (std::sscanf(line, "HORS %d %x %x %x %x %x %f %f %f %f %f %f %f %f %f %f %f %f", &id, &v[0], &v[1], &v[2], &v[3], &v[4],
                    &o[0], &o[1], &o[2], &o[3], &o[4], &o[5], &o[6], &o[7], &o[8], &o[9], &o[10], &o[11]) == 18) {
                p.m_Look = coop::horse::Look { v[0], v[1], v[2], v[3], v[4] };
                if (coop::horse::Valid(p.m_Look) && (v[0] == 0 || SaneMtx(o, 10.0f)))
                    coop::horse::g_Remote.Store(p);
            }
        } else if (std::strncmp(line, "HPRK ", 5) == 0 || std::strncmp(line, "HPR2 ", 5) == 0) {
            /* Achtergelaten paard van de partner, HPR2 een tweede : uiterlijk, matrix 3x4 in de wereld, scene (horse.hpp). */
            coop::horse::Parked p;
            float* o = p.m_Mtx;
            unsigned v[5] = {};
            char sourceStage[64] = {};
            int end = 0;
            if (std::sscanf(line + 5, "%d %x %x %x %x %x %f %f %f %f %f %f %f %f %f %f %f %f %63s %n", &id, &v[0], &v[1], &v[2], &v[3], &v[4],
                    &o[0], &o[1], &o[2], &o[3], &o[4], &o[5], &o[6], &o[7], &o[8], &o[9], &o[10], &o[11], sourceStage, &end) == 19
                && line[5 + end] == '\0' && live && SaneMtx(o, 20000.0f)
                && coop::horse::Valid(p.m_Look = coop::horse::Look { v[0], v[1], v[2], v[3], v[4] })
                && ScopeFromPeer(id, sourceStage).m_PeerTrack != 0) {
                p.m_TimeMs = coop::clock::NowMs();
                p.m_From = id;
                std::memcpy(p.m_Stage, sourceStage, sizeof(p.m_Stage));
                coop::horse::ReceiveParked(p, line[3] == '2');
            }
        } else if (unsigned actCode = 0; std::sscanf(line, "ACT %d %u", &id, &actCode) == 2) {
            /* Vanaf HoldCode : wat hij in de hand heeft, geen actie. */
            if (actCode >= coop::anim_state::HoldCode && actCode < coop::anim_state::HoldCode + coop::anim_state::HoldCount)
                coop::anim_state::SetRemoteHold(static_cast<std::uint8_t>(actCode - coop::anim_state::HoldCode));
            else if (actCode == coop::anim_state::ActChargeFlash)
                coop::puppet_look::ReceiveFlash();
            else if (coop::shock::IsCode(actCode))
                coop::puppet_look::ReceiveShock(actCode); /* meteen, net als een effect op zijn lijf */
            else if (int holdMs = 0; actCode < coop::anim_state::HoldCode && (actCode == 0 || coop::anim_state::IsExtraAction(actCode)
                    || coop::anim_state::ActionSequence(static_cast<std::uint8_t>(actCode), holdMs) != nullptr)) {
                /* Een effect op zijn lijf hoeft niet op zijn beurt te wachten, en houdt zo geen klap of schot op. */
                if (coop::anim_state::KindOfAction(static_cast<std::uint8_t>(actCode)) == coop::anim_state::ActionKind::Effect)
                    coop::puppet_look::Receive(static_cast<int>(actCode) - coop::anim_state::ActFxFirst, holdMs);
                else
                    coop::anim_state::NoteRemoteAction(static_cast<std::uint8_t>(actCode));
            } else {
                char what[32]; /* zijn module is nieuwer dan de onze */
                std::snprintf(what, sizeof(what), "actie %u", actCode);
                coop::anim_state::NotePartnerMissing(what);
            }
        } else if (unsigned fx = 0; std::sscanf(line, "KAGO %d %u", &id, &fx) == 2) {
            if (!coop::session::g_Remote.IsActive() || id != coop::session::g_Remote.Id())
                return true;
            if (fx >= coop::champion_fx::Wind && fx < coop::champion_fx::Count)
                coop::champion_fx::g_Remote[fx].store(coop::clock::NowMs(), std::memory_order_relaxed);
            else if (fx >= coop::champion_fx::ShieldCode && fx <= coop::champion_fx::ShieldCode + coop::champion_fx::MaxShieldCharges)
                coop::champion_fx::ReceiveShield(fx - coop::champion_fx::ShieldCode);
        } else
            return false;
        return true;
    }

#if COOP_POP != 1
    bool ReceiveCopy(const char* line, bool live) {
        if (ReceiveSentAt(line))
            return true;
        if (Place p; std::strncmp(line, "MTX ", 4) == 0) {
            if (ReadPlace(line, p))
                SetPlace(p, coop::clock::NowMs());
            return true;
        }
        if (int id = 0, life = 0, max = 0; std::sscanf(line, "HP %d %d %d", &id, &life, &max) == 3) {
            if (life >= 0 && max > 0 && max <= 1000 && life <= max + 1000)
                coop::status::g_RemoteLife.store(life);
            return true;
        }
        return Receive(line, live);
    }

    void Forget() {
        coop::session::g_Remote.SetInactive();
        coop::anim_state::g_Remote.store(coop::anim_state::Ground);
        coop::anim_state::ResetRemoteHold();
        coop::champion_fx::ClearRemote();
        coop::status::g_RemoteLife.store(-1);
        for (auto& piece : coop::gear::g_Remote)
            piece.store(0);
        for (int i = 0; i < coop::weapons::Slots; i++) {
            coop::weapons::g_Remote[i].Write({});
            coop::weapons::g_RemoteFireAt[i].store(0, std::memory_order_relaxed);
        }
        coop::vehicle::g_Remote.Store(coop::vehicle::Pose {});
        coop::vehicle::g_RemoteParked.Store(coop::vehicle::Parked {});
        coop::horse::ForgetRemote();
    }
#endif

}
