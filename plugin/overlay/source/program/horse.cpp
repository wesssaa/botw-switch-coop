#include "horse.hpp"

#include "anim_state.hpp"
#include "game.hpp"
#include "leftovers.hpp"

#include "lib.hpp"
#include <lib/log/logger_mgr.hpp>

#include <cmath>
#include <cstdio>
#include <cstring>

namespace coop::horse {

    namespace {

        /* out = inverse(a) * b, starre matrices 3x4 (rijen). */
        void Relative(const float* a, const float* b, float* out) {
            const float t[3] = { b[3] - a[3], b[7] - a[7], b[11] - a[11] };
            for (int r = 0; r < 3; r++) {
                for (int c = 0; c < 3; c++)
                    out[r * 4 + c] = a[r] * b[c] + a[4 + r] * b[4 + c] + a[8 + r] * b[8 + c];
                out[r * 4 + 3] = a[r] * t[0] + a[4 + r] * t[1] + a[8 + r] * t[2];
            }
        }

        /* out = a * b. */
        void Compose(const float* a, const float* b, float* out) {
            for (int r = 0; r < 3; r++) {
                for (int c = 0; c < 3; c++)
                    out[r * 4 + c] = a[r * 4] * b[c] + a[r * 4 + 1] * b[4 + c] + a[r * 4 + 2] * b[8 + c];
                out[r * 4 + 3] = a[r * 4] * b[3] + a[r * 4 + 1] * b[7] + a[r * 4 + 2] * b[11] + a[r * 4 + 3];
            }
        }

        template <typename T>
        bool TryRead(const SeqValue<T>& value, T& out) {
            for (int attempt = 0; attempt < 64; attempt++)
                if (value.TryLoad(out))
                    return true;
            return false;
        }

        /* Achtervoegsels van zadel en teugels : nummer = plaats in de lijst + 1. */
        constexpr const char* PartIds[] = { "00", "01", "02", "03", "04", "05", "06", "10", "00L", "00S" };

        /* ---- Lokale speler ---- */

        constexpr int ScanEvery = 3;          /* 10 metingen per seconde bij 30 beelden/s */
        constexpr float MaxFlat = 1.5f;       /* Link zit boven het midden van zijn paard */
        constexpr float MaxHeight = 3.0f;
        constexpr float MaxPart = 2.2f;       /* manen, zadel en teugels tot het paard */
        constexpr int SettleScans = 3;        /* uiterlijk moet drie metingen gelijk zijn */
        constexpr int MaxMisses = 10;

        /* Karakter per nummer, uit GeneralParamList (Horse.Nature 0) van GameRomHorse01..23 ; de rest is 2 (Touchy). */
        constexpr std::uint32_t DocileMask = 1u << 1 | 1u << 2 | 1u << 4 | 1u << 8 | 1u << 11 | 1u << 16 | 1u << 21 | 1u << 22 | 1u << 23;

        bool Digit(char c) { return c >= '0' && c <= '9'; }

        /* Lijf en vacht (zonder beeld) van een acteurnaam ; zadels en teugels beginnen ook met GameRomHorse. */
        std::uint32_t BodyOf(const char* name, std::uint32_t& coat) {
            constexpr std::size_t Prefix = 12;
            coat = 0;
            if (std::strncmp(name, "GameRomHorse", Prefix) != 0)
                return BodyNone;
            const char* rest = name + Prefix;
            if (std::strcmp(rest, "00L") == 0)
                return BodyLarge;
            if (std::strcmp(rest, "00S") == 0)
                return BodyDonkey;
            if (std::strcmp(rest, "Bone") == 0 || std::strcmp(rest, "Bone_AllDay") == 0)
                return BodyBone;
            if (std::strcmp(rest, "Nushi") == 0)
                return BodyNushi;
            if (std::strcmp(rest, "Epona") == 0) {
                coat = CoatEpona;
                return BodyHorse;
            }
            if (std::strcmp(rest, "Zelda") == 0) {
                coat = CoatZelda;
                return BodyHorse;
            }
            if (rest[0] == '\0') {
                coat = CoatFrames;
                return BodyHorse;
            }
            if (Digit(rest[0]) && Digit(rest[1]) && rest[2] == '\0') {
                const int n = (rest[0] - '0') * 10 + (rest[1] - '0');
                coat = n < 32 && (DocileMask >> n & 1u) != 0 ? 0 : CoatFrames;
                return BodyHorse;
            }
            return BodyNone;
        }

        std::uint32_t PartOf(const char* name, const char* prefix, std::uint32_t count) {
            const std::size_t n = std::strlen(prefix);
            if (std::strncmp(name, prefix, n) != 0)
                return 0;
            for (std::uint32_t i = 1; i < count; i++)
                if (std::strcmp(name + n, PartIds[i - 1]) == 0)
                    return i;
            return 0;
        }

        /* _Reduction is dezelfde manen met minder vlakken ; Horse_Link_Mane_Grabbed* zijn de plukjes in Links hand. */
        std::uint32_t ManeOf(const char* name) {
            constexpr std::size_t Prefix = 15;
            if (std::strncmp(name, "Horse_Link_Mane", Prefix) != 0)
                return 0;
            const char* rest = name + Prefix;
            if (rest[0] == '\0' || std::strcmp(rest, "_Reduction") == 0)
                return 1;
            if (std::strcmp(rest, "_00L") == 0 || std::strcmp(rest, "_00L_Reduction") == 0)
                return 11;
            if (rest[0] == '_' && rest[1] == '0' && rest[2] >= '1' && rest[2] <= '9'
                && (rest[3] == '\0' || std::strcmp(rest + 3, "_Reduction") == 0))
                return static_cast<std::uint32_t>(rest[2] - '0') + 1;
            return 0;
        }

        /*
         * Beeld van de vachtclip : Horse_CollarType, dat het paard zelf bewaart op +0xb78 (main 1.9.0 : 0x11a7ea4 kiest het,
         * 0x11a7ee8 zet het op de clip, 0x11bf140 schrijft het in de stalgegevens). Alleen lezen.
         */
        constexpr std::uintptr_t Horse_CollarType = 0xb78;

        struct BodyScan {
            float m_Link[3];
            std::uintptr_t m_Actor;
            float m_Best;
            std::uint32_t m_Body, m_Coat;
        };

        bool ScanBody(const coop::game::ActorInfo& info, void* user) {
            auto& s = *static_cast<BodyScan*>(user);
            std::uint32_t coat = 0;
            const std::uint32_t body = BodyOf(info.m_Name, coat);
            if (body == BodyNone)
                return false;
            const float dx = info.m_Pos[0] - s.m_Link[0], dy = info.m_Pos[1] - s.m_Link[1], dz = info.m_Pos[2] - s.m_Link[2];
            const float flat = dx * dx + dz * dz;
            if (flat <= MaxFlat * MaxFlat && std::fabs(dy) <= MaxHeight && flat < s.m_Best) {
                s.m_Best = flat;
                s.m_Actor = info.m_Actor;
                s.m_Body = body;
                s.m_Coat = coat;
            }
            return false;
        }

        struct PartScan {
            float m_Horse[3];
            float m_Best[3];           /* manen, zadel, teugels */
            std::uint32_t m_Found[3];
        };

        bool ScanParts(const coop::game::ActorInfo& info, void* user) {
            auto& s = *static_cast<PartScan*>(user);
            int k = 0;
            std::uint32_t id = ManeOf(info.m_Name);
            if (id == 0) {
                k = 1;
                id = PartOf(info.m_Name, "GameRomHorseSaddle_", SaddleCount);
            }
            if (id == 0) {
                k = 2;
                id = PartOf(info.m_Name, "GameRomHorseReins_", ReinsCount);
            }
            if (id == 0)
                return false;
            const float dx = info.m_Pos[0] - s.m_Horse[0], dy = info.m_Pos[1] - s.m_Horse[1], dz = info.m_Pos[2] - s.m_Horse[2];
            const float d = dx * dx + dy * dy + dz * dz;
            if (d < s.m_Best[k]) {
                s.m_Best[k] = d;
                s.m_Found[k] = id;
            }
            return false;
        }

        bool Measure(Pose& out) {
            coop::game::PlayerState st;
            if (!coop::game::ReadPlayer(st) || st.m_PlayerActor == 0)
                return false;
            BodyScan b {};
            std::memcpy(b.m_Link, st.m_Pos, sizeof(b.m_Link));
            b.m_Best = 1e9f;
            coop::game::ForEachListedActor(ScanBody, &b);
            if (b.m_Actor == 0)
                return false;
            float link[12], m[12];
            coop::game::GetActorMtx(st.m_PlayerActor, link);
            coop::game::GetActorMtx(b.m_Actor, m);
            Relative(link, m, out.m_Rel);
            out.m_Look = Look {};
            out.m_Look.m_Body = b.m_Body;
            out.m_Look.m_Coat = b.m_Coat;
            if (b.m_Body == BodyHorse && b.m_Coat < CoatEpona && coop::game::CanReadMemory(b.m_Actor + Horse_CollarType, sizeof(std::int32_t))) {
                const auto frame = *reinterpret_cast<const std::int32_t*>(b.m_Actor + Horse_CollarType);
                if (frame >= 0 && frame < static_cast<std::int32_t>(CoatFrames))
                    out.m_Look.m_Coat = b.m_Coat + static_cast<std::uint32_t>(frame);
            }
            PartScan p {};
            for (int i = 0; i < 3; i++) {
                p.m_Horse[i] = m[i * 4 + 3];
                p.m_Best[i] = MaxPart * MaxPart;
            }
            coop::game::ForEachListedActor(ScanParts, &p);
            out.m_Look.m_Mane = p.m_Found[0];
            out.m_Look.m_Saddle = p.m_Found[1];
            out.m_Look.m_Reins = p.m_Found[2];
            return true;
        }

        std::uint64_t s_LocalFrames = 0;
        Pose s_Sent {};              /* laatst doorgegeven */
        Look s_Candidate {};
        int s_CandidateScans = 0;
        int s_Misses = 0;
        int s_LocalLogs = 0;

        /* ---- Partner ---- */

        /* Kleur van de manen bij elke vacht (build_puppet.py, MANE_COLORS) : 0 zwart, 1 zand, 2 wit, 3 bruin, 4 grijs,
           5 groengrijs. Beelden met dezelfde kleur in Horse_Link_Mane_Collar_Docile en _Touchy zijn samengenomen. */
        constexpr char ManeColorDocile[] = "011001111220033313311010000004";
        constexpr char ManeColorTouchy[] = "011100313333100500225555500002";
        static_assert(sizeof(ManeColorDocile) == CoatFrames + 1 && sizeof(ManeColorTouchy) == CoatFrames + 1);

        int ManeColor(std::uint32_t coat) {
            if (coat == CoatEpona)
                return 6;
            if (coat == CoatZelda)
                return 7;
            return (coat < CoatFrames ? ManeColorDocile[coat] : ManeColorTouchy[coat - CoatFrames]) - '0';
        }

        enum Slot { SlotBody, SlotMane, SlotSaddle, SlotReins, SlotCount };

        /* Naam van de modelacteur ; leeg als er niets te tonen is. */
        void ShownName(int slot, const Look& l, char (&out)[32]) {
            out[0] = '\0';
            if (l.m_Body == BodyNone)
                return;
            if (slot == SlotBody) {
                constexpr const char* Names[BodyCount] = { "", "", "CoopHorse_L", "CoopHorse_S", "CoopHorse_Bone", "CoopHorse_Nushi" };
                if (l.m_Body != BodyHorse)
                    std::snprintf(out, sizeof(out), "%s", Names[l.m_Body]);
                else if (l.m_Coat >= CoatEpona)
                    std::snprintf(out, sizeof(out), "CoopHorse_%s", l.m_Coat == CoatEpona ? "Epona" : "Zelda");
                else
                    std::snprintf(out, sizeof(out), "CoopHorse_%s%02u", l.m_Coat < CoatFrames ? "Docile" : "Touchy",
                        static_cast<unsigned>(l.m_Coat % CoatFrames));
            } else if (slot == SlotMane && l.m_Mane == ManeCount - 1)
                std::snprintf(out, sizeof(out), "CoopMane_00L");
            else if (slot == SlotMane && l.m_Mane != 0)
                std::snprintf(out, sizeof(out), "CoopMane_%02u_C%d", static_cast<unsigned>(l.m_Mane - 1), ManeColor(l.m_Coat));
            else if (slot == SlotSaddle && l.m_Saddle != 0)
                std::snprintf(out, sizeof(out), "CoopSaddle_%s", PartIds[l.m_Saddle - 1]);
            else if (slot == SlotReins && l.m_Reins != 0)
                std::snprintf(out, sizeof(out), "CoopReins_%s", PartIds[l.m_Reins - 1]);
        }

        /* Namen blijven altijd staan : het spel kan een naam nog lezen nadat de aanvraag is geannuleerd. */
        struct Name {
            char m_Text[32];
            bool m_Missing;     /* pakket ontbreekt in de RomFS van de mod */
        };
        constexpr int MaxNames = 192;   /* build_puppet.py maakt er 166 */
        Name s_Names[MaxNames] = {};
        int s_NameCount = 0;

        const Name* FindName(const char* text) {
            for (int i = 0; i < s_NameCount; i++)
                if (std::strcmp(s_Names[i].m_Text, text) == 0)
                    return &s_Names[i];
            if (s_NameCount >= MaxNames)
                return nullptr;
            Name& n = s_Names[s_NameCount++];
            std::snprintf(n.m_Text, sizeof(n.m_Text), "%s", text);
            char path[96];
            std::snprintf(path, sizeof(path), "content:/Actor/Pack/%s.sbactorpack", n.m_Text);
            n.m_Missing = !coop::game::ContentFileExists(path);
            if (n.m_Missing)
                Logging.Log("[botw-coop] paard van de partner : \"%s\" niet geinstalleerd, niet te zien", n.m_Text);
            return &n;
        }

        enum class State { None, Idle, Requested, Alive, Failed, GaveUp };

        struct Part {
            const Name* m_Name = nullptr;
            State m_State = State::None;
            std::uintptr_t m_Actor = 0;
            coop::game::ActorHandle m_Handle;
            std::uint64_t m_Since = 0;
            std::uint64_t m_RetryAfter = 0;
            int m_Failures = 0;
            int m_Missing = 0;                  /* beelden achter elkaar niet te vinden (leftovers.hpp) */
        };
        Part s_Parts[SlotCount];
        constexpr int MaxFailures = 5;
        constexpr std::uint64_t MinChangeFrames = 30;   /* zo lang minstens tussen twee keer wisselen van uiterlijk */

        std::uint64_t s_Frames = 0;
        std::uint64_t s_ChangedAt = 0;
        std::uint64_t s_RejoinAt = 0;       /* tweede gezamenlijke start : een net gemaakt acteur negeert soms de eerste */
        Pose s_Want {};
        Look s_Shown {};
        float s_Rel[12] = {};
        bool s_HasRel = false;
        const char* s_Sequence = "Wait";

        void Clear(Part& p, bool deleteActor) {
            if (p.m_State == State::Requested)
                coop::game::CancelActorRequest(p.m_Handle);
            if (deleteActor && p.m_Actor != 0 && coop::game::IsActorListed(p.m_Actor)) {
                coop::game::DeleteActor(p.m_Actor);
                Logging.Log("[botw-coop] paard van de partner : \"%s\" weggehaald", p.m_Name->m_Text);
            } else if (deleteActor && p.m_Actor != 0)
                coop::leftovers::Add(p.m_Actor, p.m_Name->m_Text);
            p = Part {};
        }

        void Fail(Part& p, const char* why) {
            if (p.m_Actor != 0)
                coop::leftovers::Add(p.m_Actor, p.m_Name->m_Text);
            p.m_Actor = 0;
            p.m_Since = s_Frames;
            p.m_RetryAfter = 150ull << p.m_Failures;   /* 5, 10, 20, 40 s, zoals vehicle.cpp */
            p.m_State = ++p.m_Failures >= MaxFailures ? State::GaveUp : State::Failed;
            Logging.Log("[botw-coop] paard van de partner : \"%s\" %s (mislukking %d/%d)", p.m_Name->m_Text, why, p.m_Failures, MaxFailures);
        }

        void SetLook(const Look& look) {
            for (int k = 0; k < SlotCount; k++) {
                char text[32];
                ShownName(k, look, text);
                Part& p = s_Parts[k];
                if (p.m_Name != nullptr && std::strcmp(p.m_Name->m_Text, text) == 0)
                    continue;
                Clear(p, true);
                if (text[0] == '\0')
                    continue;
                p.m_Name = FindName(text);
                p.m_State = p.m_Name == nullptr || p.m_Name->m_Missing ? State::None : State::Idle;
            }
            s_Shown = look;
            s_ChangedAt = s_Frames;
        }

        /* Reeks van het paard bij die van de ruiter ; iets anders (een slag met het zwaard) laat het paard doorlopen. */
        const char* HorseSequence(const char* rider) {
            struct Pair { const char* m_Rider; const char* m_Horse; };
            constexpr Pair Pairs[] = {
                { "HorseWait", "Wait" }, { "HorseG1", "G1" }, { "HorseG2", "G2" }, { "HorseG3", "G3" }, { "HorseTop", "Top" },
                { "HorseJump3", "Jump3" }, { "HorseJump3S", "Jump3S" }, { "HorseJumpT", "JumpT" }, { "HorseJumpTS", "JumpTS" },
            };
            if (rider != nullptr)
                for (const Pair& p : Pairs)
                    if (std::strcmp(rider, p.m_Rider) == 0)
                        return p.m_Horse;
            return s_Sequence;
        }

        bool NormalizeRow(float* r) {
            const float n = std::sqrt(r[0] * r[0] + r[1] * r[1] + r[2] * r[2]);
            if (!(n > 0.001f))
                return false;
            for (int i = 0; i < 3; i++)
                r[i] /= n;
            return true;
        }

        /* De plek komt 10 keer per seconde binnen : vloeiend ernaartoe, behalve bij een grote sprong. */
        void SmoothRel() {
            const float dx = s_Want.m_Rel[3] - s_Rel[3], dy = s_Want.m_Rel[7] - s_Rel[7], dz = s_Want.m_Rel[11] - s_Rel[11];
            if (s_HasRel && dx * dx + dy * dy + dz * dz < 1.0f) {
                for (int i = 0; i < 12; i++)
                    s_Rel[i] += (s_Want.m_Rel[i] - s_Rel[i]) * 0.3f;
                /* Rijen weer loodrecht en met lengte 1. */
                float* a = s_Rel;
                float* b = s_Rel + 4;
                float* c = s_Rel + 8;
                if (NormalizeRow(a)) {
                    const float d = a[0] * b[0] + a[1] * b[1] + a[2] * b[2];
                    for (int i = 0; i < 3; i++)
                        b[i] -= a[i] * d;
                    if (NormalizeRow(b)) {
                        c[0] = a[1] * b[2] - a[2] * b[1];
                        c[1] = a[2] * b[0] - a[0] * b[2];
                        c[2] = a[0] * b[1] - a[1] * b[0];
                        return;
                    }
                }
            }
            std::memcpy(s_Rel, s_Want.m_Rel, sizeof(s_Rel));
            s_HasRel = true;
        }

        /* true : het onderdeel verscheen dit beeld. */
        bool Update(Part& p, const float world[12], bool& requested) {
            switch (p.m_State) {
                case State::None:
                case State::GaveUp:
                    break;
                case State::Idle: {
                    if (requested)
                        break;      /* hoogstens een aanvraag per beeld */
                    requested = true;
                    const float pos[3] = { world[3], world[7], world[11] };
                    p.m_Handle = coop::game::ActorHandle {};
                    if (coop::game::RequestCreateActor(p.m_Name->m_Text, pos, p.m_Handle)) {
                        p.m_Since = s_Frames;
                        p.m_State = State::Requested;
                    } else
                        Fail(p, "geweigerd door het spel");
                    break;
                }
                case State::Requested: {
                    const int status = coop::game::GetHandleStatus(p.m_Handle);
                    const std::uintptr_t actor = status == 2 ? coop::game::ReleaseAndWakeActor(p.m_Handle) : 0;
                    if (actor != 0) {
                        coop::leftovers::Forget(actor);
                        p.m_Actor = actor;
                        p.m_Missing = 0;
                        p.m_State = State::Alive;
                        coop::game::SetActorMtx(actor, world);
                        Logging.Log("[botw-coop] paard van de partner : \"%s\" GEMAAKT na %lu frames", p.m_Name->m_Text, s_Frames - p.m_Since);
                        return true;
                    }
                    if (p.m_Handle.m_Failed || status == 3 || status == 5 || s_Frames - p.m_Since > 600) {
                        coop::game::CancelActorRequest(p.m_Handle);
                        Fail(p, "niet gemaakt");
                    }
                    break;
                }
                case State::Failed:
                    if (s_Frames - p.m_Since > p.m_RetryAfter)
                        p.m_State = State::Idle;
                    break;
                case State::Alive:
                    if (!coop::game::IsActorListed(p.m_Actor)) {
                        if (++p.m_Missing > coop::leftovers::MissingFrames)
                            Fail(p, "door het spel gewist");
                    } else if (coop::game::GetActorState(p.m_Actor) == 3)
                        Fail(p, "door het spel gewist");
                    else {
                        p.m_Missing = 0;
                        coop::game::SetActorMtx(p.m_Actor, world);
                    }
                    break;
            }
            return false;
        }

    }

    Pose ReadLocal() {
        static Pose s_Last {}; /* alleen de netwerkthread */
        Pose p;
        if (TryRead(g_Local, p))
            s_Last = p;
        return s_Last;
    }

    void OnFrameLocal() {
        if (++s_LocalFrames % ScanEvery != 0)
            return;
        const Look before = s_Sent.m_Look;
        Pose now {};
        if (!coop::game::IsWorldReady() || coop::anim_state::Local() != coop::anim_state::Horse) {
            s_Sent = Pose {};
            s_CandidateScans = s_Misses = 0;
        } else if (Measure(now)) {
            s_Misses = 0;
            if (now.m_Look != s_Candidate) {
                s_Candidate = now.m_Look;
                s_CandidateScans = 0;
            }
            if (++s_CandidateScans >= SettleScans)
                s_Sent.m_Look = now.m_Look;
            std::memcpy(s_Sent.m_Rel, now.m_Rel, sizeof(now.m_Rel));
        } else if (++s_Misses >= MaxMisses) {
            if (s_Misses == MaxMisses && s_LocalLogs++ < 40)
                Logging.Log("[botw-coop] paard : Link rijdt, maar geen bekend paard onder hem gevonden");
            s_Sent = Pose {};
            s_CandidateScans = 0;
        }
        if (s_Sent.m_Look != before && s_LocalLogs++ < 40) {
            const Look& l = s_Sent.m_Look;
            Logging.Log("[botw-coop] paard : lijf %u vacht %u manen %u zadel %u teugels %u, plek t.o.v. Link (%.2f, %.2f, %.2f)",
                l.m_Body, l.m_Coat, l.m_Mane, l.m_Saddle, l.m_Reins, static_cast<double>(s_Sent.m_Rel[3]),
                static_cast<double>(s_Sent.m_Rel[7]), static_cast<double>(s_Sent.m_Rel[11]));
        }
        g_Local.Store(s_Sent);
    }

    bool OnFramePuppet(const float puppetMtx[12], const char* riderSequence, bool restart) {
        s_Frames++;
        TryRead(g_Remote, s_Want);
        const Look& want = s_Want.m_Look;
        if (want != s_Shown && (want.m_Body == BodyNone || s_Shown.m_Body == BodyNone || s_Frames - s_ChangedAt >= MinChangeFrames))
            SetLook(want);
        if (s_Shown.m_Body == BodyNone || want.m_Body == BodyNone) {
            s_HasRel = false;
            s_Sequence = "Wait";
            return false;
        }
        SmoothRel();
        float world[12];
        Compose(puppetMtx, s_Rel, world);

        /* Manen, zadel en teugels pas als het lijf er staat : anders zweeft er een los zadel. */
        bool requested = false, appeared = false;
        for (int k = 0; k < SlotCount; k++) {
            Part& p = s_Parts[k];
            if (k != SlotBody && s_Parts[SlotBody].m_State != State::Alive) {
                if (p.m_State == State::Alive || p.m_State == State::Requested) {
                    const Name* const name = p.m_Name;
                    const int failures = p.m_Failures;
                    Clear(p, true);
                    p.m_Name = name;
                    p.m_Failures = failures;
                    p.m_State = State::Idle;
                }
                continue;
            }
            appeared |= Update(p, world, requested);
        }

        /* Een slag van de ruiter laat het paard gewoon doorlopen. */
        restart = restart && riderSequence != nullptr && std::strncmp(riderSequence, "Horse", 5) == 0;
        const char* const sequence = HorseSequence(riderSequence);
        if (sequence != s_Sequence || restart || appeared) {
            s_Sequence = sequence;
            for (const Part& p : s_Parts)
                if (p.m_State == State::Alive)
                    coop::game::PlayActorSequence(p.m_Actor, sequence);
        }
        if (appeared)
            s_RejoinAt = s_Frames + 30;
        const bool rejoin = s_RejoinAt != 0 && s_Frames >= s_RejoinAt;
        if (rejoin)
            s_RejoinAt = 0;
        return appeared || rejoin;
    }

    void RemoveAll(bool deleteActors) {
        for (Part& p : s_Parts)
            Clear(p, deleteActors);
        s_Shown = Look {};
        s_HasRel = false;
        s_RejoinAt = 0;
        s_Sequence = "Wait";
    }

}
