#include "horse.hpp"

#include "anim_state.hpp"
#include "game.hpp"
#include "leftovers.hpp"
#include "parked.hpp"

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

        Look LookOf(std::uintptr_t actor, std::uint32_t body, std::uint32_t coat) {
            Look l {};
            l.m_Body = body;
            l.m_Coat = coat;
            if (body == BodyHorse && coat < CoatEpona && coop::game::CanReadMemory(actor + Horse_CollarType, sizeof(std::int32_t))) {
                const auto frame = *reinterpret_cast<const std::int32_t*>(actor + Horse_CollarType);
                if (frame >= 0 && frame < static_cast<std::int32_t>(CoatFrames))
                    l.m_Coat = coat + static_cast<std::uint32_t>(frame);
            }
            float m[12];
            coop::game::GetActorMtx(actor, m);
            PartScan p {};
            for (int i = 0; i < 3; i++) {
                p.m_Horse[i] = m[i * 4 + 3];
                p.m_Best[i] = MaxPart * MaxPart;
            }
            coop::game::ForEachListedActor(ScanParts, &p);
            l.m_Mane = p.m_Found[0];
            l.m_Saddle = p.m_Found[1];
            l.m_Reins = p.m_Found[2];
            return l;
        }

        bool Measure(Pose& out, std::uintptr_t& actor) {
            coop::game::PlayerState st;
            if (!coop::game::ReadPlayer(st) || st.m_PlayerActor == 0)
                return false;
            BodyScan b {};
            std::memcpy(b.m_Link, st.m_Pos, sizeof(b.m_Link));
            b.m_Best = 1e9f;
            coop::game::ForEachListedActor(ScanBody, &b);
            if (b.m_Actor == 0)
                return false;
            actor = b.m_Actor;
            float link[12], m[12];
            coop::game::GetActorMtx(st.m_PlayerActor, link);
            coop::game::GetActorMtx(b.m_Actor, m);
            Relative(link, m, out.m_Rel);
            out.m_Look = LookOf(b.m_Actor, b.m_Body, b.m_Coat);
            return true;
        }

        std::uint64_t s_LocalFrames = 0;
        Pose s_Sent {};              /* laatst doorgegeven */
        Look s_Candidate {};
        int s_CandidateScans = 0;
        int s_Misses = 0;
        int s_LocalLogs = 0;

        /*
         * Laatst bereden paard. Het adres kan na het wissen naar een ander acteur gaan : daarom ook het procesnummer
         * (leftovers.hpp) en de naam. Na het laden is het paard een nieuw acteur : FindAgain zoekt het op zijn uiterlijk terug.
         */
        struct Own {
            std::uintptr_t m_Actor = 0;
            std::uint32_t m_Id = 0;
            std::uint64_t m_Stage = 0;
            Look m_Look;
            bool m_LifeKnown = false;   /* tijdens het rijden een leven boven 0 gelezen : dan is 0 later echt dood */
        };
        Own s_Own {};
        Look s_LastLook {};             /* blijft na het laden */
        std::uint32_t s_DeadId = 0;
        Parked s_LocalParked {};
        int s_ParkedMisses = 0;
        int s_ParkedLogs = 0;
        constexpr int ParkedMaxMisses = 10;

        void Remember(std::uintptr_t actor, const Look& look) {
            const std::uint32_t id = coop::game::GetActorId(actor);
            s_Own = Own {};
            if (id != 0 && id == s_DeadId)
                return;     /* Link kan nog even op het dode paard zitten */
            s_LastLook = look;
            if (id != 0)
                s_Own = Own { actor, id, coop::game::ReadLoadedStage().m_Revision, look };
        }

        bool OwnStillThere(std::uint64_t stageRevision) {
            std::uint32_t coat = 0;
            return s_Own.m_Actor != 0 && stageRevision != 0 && s_Own.m_Stage == stageRevision
                && coop::game::IsActorListed(s_Own.m_Actor) && coop::game::GetActorId(s_Own.m_Actor) == s_Own.m_Id
                && BodyOf(coop::game::GetActorName(s_Own.m_Actor), coat) == s_Own.m_Look.m_Body;
        }

        void CheckLife() {
            int life = 0;
            if (s_Own.m_Actor == 0 || !coop::game::GetActorLifeValue(s_Own.m_Actor, life))
                return;
            if (life > 0) {
                if (!s_Own.m_LifeKnown && s_ParkedLogs++ < 40)
                    Logging.Log("[botw-coop] eigen paard : leven %d", life);
                s_Own.m_LifeKnown = true;
            } else if (s_Own.m_LifeKnown) {
                Logging.Log("[botw-coop] eigen paard : dood (leven %d)", life);
                s_DeadId = s_Own.m_Id;
                s_Own = Own {};
                s_LastLook = Look {};
            }
        }

        struct AgainScan {
            std::uintptr_t m_Actor[16];
            std::uint32_t m_Body[16], m_Coat[16];
            int m_Count;
        };

        bool ScanAgain(const coop::game::ActorInfo& info, void* user) {
            auto& s = *static_cast<AgainScan*>(user);
            std::uint32_t coat = 0;
            const std::uint32_t body = BodyOf(info.m_Name, coat);
            if (body != s_LastLook.m_Body || coop::game::GetActorState(info.m_Actor) != 1)
                return false;
            s.m_Actor[s.m_Count] = info.m_Actor;
            s.m_Body[s.m_Count] = body;
            s.m_Coat[s.m_Count] = coat;
            return ++s.m_Count == 16;
        }

        /* Hetzelfde paard na laden of na een tijd buiten bereik. Alleen met zadel en teugels (een wild paard heeft die niet) en
           alleen als er precies een zo uitziet ; bij twijfel niets tonen. */
        void FindAgain() {
            if (s_LastLook.m_Body == BodyNone || s_LastLook.m_Saddle == 0 || s_LastLook.m_Reins == 0)
                return;
            AgainScan s {};
            coop::game::ForEachListedActor(ScanAgain, &s);
            std::uintptr_t found = 0;
            for (int i = 0; i < s.m_Count; i++)
                if (LookOf(s.m_Actor[i], s.m_Body[i], s.m_Coat[i]) == s_LastLook) {
                    if (found != 0)
                        return;
                    found = s.m_Actor[i];
                }
            if (found == 0)
                return;
            const Look look = s_LastLook;
            Remember(found, look);
            if (s_ParkedLogs++ < 40)
                Logging.Log("[botw-coop] eigen paard : teruggevonden aan zijn uiterlijk");
        }

        void MeasureParked(bool ready, bool riding) {
            const auto stage = coop::game::ReadLoadedStage();
            Parked p {};
            p.m_Scope.m_StageRevision = stage.m_Revision;
            if (!ready || (!riding && !OwnStillThere(stage.m_Revision)))
                s_Own = Own {};
            else
                CheckLife();
            if (ready && !riding && s_Own.m_Actor == 0 && stage.m_Revision != 0 && s_LocalFrames % (ScanEvery * 20) == 0)
                FindAgain();
            if (s_Own.m_Actor != 0 && !riding) {
                /* Actief, of op afstand in slaap gevallen ; heel even iets anders : het laatste blijft staan. */
                const int state = coop::game::GetActorState(s_Own.m_Actor);
                if (state == 1 || state == 2) {
                    p.m_Look = s_Own.m_Look;
                    coop::game::GetActorMtx(s_Own.m_Actor, p.m_Mtx);
                    s_ParkedMisses = 0;
                } else if (s_LocalParked.m_Look.m_Body != BodyNone && ++s_ParkedMisses <= ParkedMaxMisses)
                    return;
            }
            if (p.m_Look.m_Body != s_LocalParked.m_Look.m_Body && s_ParkedLogs++ < 40)
                Logging.Log("[botw-coop] achtergelaten paard : %s (%.2f, %.2f, %.2f)", p.m_Look.m_Body != BodyNone ? "staat op" : riding ? "opgestapt" : "weg",
                    static_cast<double>(p.m_Mtx[3]), static_cast<double>(p.m_Mtx[7]), static_cast<double>(p.m_Mtx[11]));
            s_LocalParked = p;
            g_LocalParked.Store(p);
        }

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
            std::uint32_t m_Id = 0;
            coop::game::ActorHandle m_Handle {};
            std::uint64_t m_Since = 0;
            std::uint64_t m_RetryAfter = 0;
            int m_Failures = 0;
            int m_Missing = 0;                  /* beelden achter elkaar niet te vinden (leftovers.hpp) */
        };

        /* Ook de naam : is het adres hergebruikt, dan blijven we van dat andere acteur af (zoals het eigen paard). */
        bool IsOurs(const Part& p) {
            return p.m_Name != nullptr && coop::leftovers::Is(p.m_Actor, p.m_Id, p.m_Name->m_Text);
        }

        constexpr int MaxFailures = 5;
        constexpr std::uint64_t MinChangeFrames = 30;   /* zo lang minstens tussen twee keer wisselen van uiterlijk */

        /* Een paard van losse onderdelen. Twee stuks : onder de pop, en het achtergelaten paard. */
        struct Model {
            const char* m_Label;
            Part m_Parts[SlotCount] {};
            std::uint64_t m_Frames = 0;
            std::uint64_t m_ChangedAt = 0;
            Look m_Shown {};

            void Clear(Part& p, bool deleteActor) {
                if (p.m_State == State::Requested)
                    coop::game::CancelActorRequest(p.m_Handle);
                if (deleteActor && IsOurs(p)) {
                    coop::game::DeleteActor(p.m_Actor);
                    Logging.Log("[botw-coop] %s van de partner : \"%s\" weggehaald", m_Label, p.m_Name->m_Text);
                } else if (deleteActor && p.m_Actor != 0 && p.m_Name != nullptr)
                    coop::leftovers::Add(p.m_Actor, p.m_Id, p.m_Name->m_Text);
                p = Part {};
            }

            void ClearAll(bool deleteActors) {
                for (Part& p : m_Parts)
                    Clear(p, deleteActors);
                m_Shown = Look {};
            }

            /* Acteur weg, maar naam en een lopende wachttijd (Failed, GaveUp) blijven. */
            void Hide(Part& p) {
                if (p.m_State != State::Alive && p.m_State != State::Requested)
                    return;
                const Name* const name = p.m_Name;
                const int failures = p.m_Failures;
                Clear(p, true);
                p.m_Name = name;
                p.m_Failures = failures;
                p.m_State = State::Idle;
            }

            void HideAll() {
                for (Part& p : m_Parts)
                    Hide(p);
            }

            void Fail(Part& p, const char* why) {
                coop::leftovers::Add(p.m_Actor, p.m_Id, p.m_Name->m_Text);
                p.m_Actor = 0;
                p.m_Since = m_Frames;
                p.m_RetryAfter = 150ull << p.m_Failures;   /* 5, 10, 20, 40 s, zoals vehicle.cpp */
                p.m_State = ++p.m_Failures >= MaxFailures ? State::GaveUp : State::Failed;
                Logging.Log("[botw-coop] %s van de partner : \"%s\" %s (mislukking %d/%d)", m_Label, p.m_Name->m_Text, why, p.m_Failures, MaxFailures);
            }

            void SetLook(const Look& look) {
                for (int k = 0; k < SlotCount; k++) {
                    char text[32];
                    ShownName(k, look, text);
                    Part& p = m_Parts[k];
                    if (p.m_Name != nullptr && std::strcmp(p.m_Name->m_Text, text) == 0)
                        continue;
                    Clear(p, true);
                    if (text[0] == '\0')
                        continue;
                    p.m_Name = FindName(text);
                    p.m_State = p.m_Name == nullptr || p.m_Name->m_Missing ? State::None : State::Idle;
                }
                m_Shown = look;
                m_ChangedAt = m_Frames;
            }

            bool Update(Part& p, const float world[12], bool& requested);

            /* Manen, zadel en teugels pas als het lijf er staat : anders zweeft er een los zadel. true : er kwam iets bij. */
            bool Place(const float world[12]) {
                bool requested = false, appeared = false;
                for (int k = 0; k < SlotCount; k++) {
                    if (k != SlotBody && m_Parts[SlotBody].m_State != State::Alive)
                        Hide(m_Parts[k]);
                    else
                        appeared |= Update(m_Parts[k], world, requested);
                }
                return appeared;
            }

            void Play(const char* sequence) {
                for (const Part& p : m_Parts)
                    if (p.m_State == State::Alive && p.m_Missing == 0)
                        coop::game::PlayActorSequence(p.m_Actor, sequence);
            }
        };

        /* Statisch : het spel schrijft in de poignees tot de acteurs klaar zijn (game.hpp). */
        Model s_Ridden { "paard" };
        Model s_Parked { "achtergelaten paard" };

        std::uint64_t s_RejoinAt = 0;       /* tweede gezamenlijke start : een net gemaakt acteur negeert soms de eerste */
        Pose s_Want {};
        float s_Rel[12] = {};
        bool s_HasRel = false;
        const char* s_Sequence = "Wait";

        /* Achtergelaten paard : plek, snelheid en gang. */
        coop::parked::Gate s_ParkedGate;
        Parked s_ParkedWant {};
        Pose s_ParkedRide {};
        float s_ParkedMtx[12] = {};
        bool s_HasParked = false;
        float s_ParkedSpeed = 0.0f;
        std::uint64_t s_ParkedMs = 0;
        int s_ParkedGait = 0, s_ParkedCandidate = 0, s_ParkedCandidateFrames = 0;
        std::uint64_t s_ParkedRejoinAt = 0;

        /* Drempels van remote_actor.cpp (WantedSequence, schatting). */
        constexpr const char* Gaits[] = { "Wait", "G1", "G2", "G3", "Top" };
        int GaitOf(float speed) { return speed < 0.5f ? 0 : speed < 3.6f ? 1 : speed < 8.0f ? 2 : speed < 12.3f ? 3 : 4; }

        /* Reeks van het paard bij die van de ruiter, met of zonder iets van zijn bovenlijf erachter ("HorseG2_Aim") ; iets anders (een slag met het zwaard) laat het paard doorlopen. */
        const char* HorseSequence(const char* rider) {
            struct Pair { const char* m_Rider; const char* m_Horse; };
            constexpr Pair Pairs[] = {
                { "HorseWait", "Wait" }, { "HorseG1", "G1" }, { "HorseG2", "G2" }, { "HorseG3", "G3" }, { "HorseTop", "Top" },
                { "HorseJump3", "Jump3" }, { "HorseJump3S", "Jump3S" }, { "HorseJumpT", "JumpT" }, { "HorseJumpTS", "JumpTS" },
            };
            if (rider != nullptr)
                for (const Pair& p : Pairs)
                    if (const std::size_t n = std::strlen(p.m_Rider); std::strncmp(rider, p.m_Rider, n) == 0 && (rider[n] == '\0' || rider[n] == '_'))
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

        /* De plek komt een paar keer per seconde binnen : vloeiend ernaartoe, behalve bij een grote sprong. */
        void Smooth(float (&at)[12], const float (&want)[12], bool& known, float maxStep, float rate) {
            const float dx = want[3] - at[3], dy = want[7] - at[7], dz = want[11] - at[11];
            if (known && dx * dx + dy * dy + dz * dz < maxStep * maxStep) {
                for (int i = 0; i < 12; i++)
                    at[i] += (want[i] - at[i]) * rate;
                /* Rijen weer loodrecht en met lengte 1. */
                float* a = at;
                float* b = at + 4;
                float* c = at + 8;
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
            std::memcpy(at, want, sizeof(at));
            known = true;
        }

        /* true : het onderdeel verscheen dit beeld. */
        bool Model::Update(Part& p, const float world[12], bool& requested) {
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
                        p.m_Since = m_Frames;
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
                        p.m_Id = coop::game::GetActorId(actor);
                        p.m_Missing = 0;
                        p.m_State = State::Alive;
                        coop::game::SetActorMtx(actor, world);
                        Logging.Log("[botw-coop] %s van de partner : \"%s\" GEMAAKT na %lu frames", m_Label, p.m_Name->m_Text, m_Frames - p.m_Since);
                        p.m_Since = m_Frames;
                        return true;
                    }
                    if (p.m_Handle.m_Failed || status == 3 || status == 5 || m_Frames - p.m_Since > 600) {
                        coop::game::CancelActorRequest(p.m_Handle);
                        Fail(p, "niet gemaakt");
                    }
                    break;
                }
                case State::Failed:
                    if (m_Frames - p.m_Since > p.m_RetryAfter)
                        p.m_State = State::Idle;
                    break;
                case State::Alive:
                    if (IsOurs(p) && coop::game::GetActorState(p.m_Actor) != 3) {
                        p.m_Missing = 0;
                        if (p.m_Failures != 0 && m_Frames - p.m_Since > 1800)
                            p.m_Failures = 0;   /* een minuut goed gestaan */
                        coop::game::SetActorMtx(p.m_Actor, world);
                    } else if (IsOurs(p) || ++p.m_Missing > coop::leftovers::MissingFrames)
                        Fail(p, "door het spel gewist");
                    else if (p.m_Missing == 1)
                        Logging.Log("[botw-coop] %s van de partner : \"%s\" even niet te vinden", m_Label, p.m_Name->m_Text);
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
        std::uintptr_t actor = 0;
        const bool ready = coop::game::IsWorldReady(), riding = coop::anim_state::Local() == coop::anim_state::Horse;
        if (!ready || !riding) {
            s_Sent = Pose {};
            s_CandidateScans = s_Misses = 0;
        } else if (Measure(now, actor)) {
            s_Misses = 0;
            if (now.m_Look != s_Candidate) {
                s_Candidate = now.m_Look;
                s_CandidateScans = 0;
            }
            if (++s_CandidateScans >= SettleScans)
                s_Sent.m_Look = now.m_Look;
            std::memcpy(s_Sent.m_Rel, now.m_Rel, sizeof(now.m_Rel));
            /* Pas als het uiterlijk van juist dit paard vaststaat. */
            if (now.m_Look.m_Body != BodyNone && now.m_Look == s_Sent.m_Look
                && (s_Own.m_Actor != actor || s_Own.m_Look != now.m_Look || s_Own.m_Stage != coop::game::ReadLoadedStage().m_Revision))
                Remember(actor, now.m_Look);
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
        MeasureParked(ready, riding);
    }

    bool OnFramePuppet(const float puppetMtx[12], const char* riderSequence, bool restart) {
        s_Ridden.m_Frames++;
        TryRead(g_Remote, s_Want);
        const Look& want = s_Want.m_Look;
        if (want.m_Body != BodyNone && want != s_Ridden.m_Shown
            && (s_Ridden.m_Shown.m_Body == BodyNone || s_Ridden.m_Frames - s_Ridden.m_ChangedAt >= MinChangeFrames))
            s_Ridden.SetLook(want);
        if (want.m_Body == BodyNone) {
            /* Het uiterlijk en de mislukkingen blijven onthouden : anders remt niets het herhaald aanmaken bij op- en afstappen. */
            s_Ridden.HideAll();
            s_HasRel = false;
            s_Sequence = "Wait";
            return false;
        }
        Smooth(s_Rel, s_Want.m_Rel, s_HasRel, 1.0f, 0.3f);
        float world[12];
        Compose(puppetMtx, s_Rel, world);
        const bool appeared = s_Ridden.Place(world);

        /* Een slag van de ruiter laat het paard gewoon doorlopen. */
        restart = restart && riderSequence != nullptr && std::strncmp(riderSequence, "Horse", 5) == 0;
        const char* const sequence = HorseSequence(riderSequence);
        if (sequence != s_Sequence || restart || appeared) {
            s_Sequence = sequence;
            s_Ridden.Play(sequence);
        }
        if (appeared)
            s_RejoinAt = s_Ridden.m_Frames + 30;
        const bool rejoin = s_RejoinAt != 0 && s_Ridden.m_Frames >= s_RejoinAt;
        if (rejoin)
            s_RejoinAt = 0;
        return appeared || rejoin;
    }

    void OnFrameParked() {
        s_Parked.m_Frames++;
        const auto world = s_ParkedGate.Check();
        if (world == coop::parked::World::Out || world == coop::parked::World::Loading) {
            s_Parked.ClearAll(world == coop::parked::World::Loading);
            s_HasParked = false;
            return;
        }
        if (world != coop::parked::World::Ready)
            return;

        TryRead(g_RemoteParked, s_ParkedWant);
        TryRead(g_Remote, s_ParkedRide);
        const Parked& p = s_ParkedWant;
        /* Zichtbaar alleen als p een paard meldt : bij lijf 0 is de matrix leeg en mag hij nooit op een acteur komen. */
        if (!s_ParkedGate.Visible(p.m_Look.m_Body != BodyNone, s_ParkedRide.m_Look.m_Body != BodyNone, p.m_Scope, p.m_TimeMs, p.m_Mtx)) {
            s_Parked.HideAll();
            s_HasParked = false;
            return;
        }
        if (p.m_Look != s_Parked.m_Shown && (s_Parked.m_Shown.m_Body == BodyNone || s_Parked.m_Frames - s_Parked.m_ChangedAt >= MinChangeFrames))
            s_Parked.SetLook(p.m_Look);

        const std::uint64_t nowMs = coop::clock::NowMs();
        const float fromX = s_ParkedMtx[3], fromZ = s_ParkedMtx[11];
        const bool known = s_HasParked;
        Smooth(s_ParkedMtx, p.m_Mtx, s_HasParked, 6.0f, 0.2f);
        if (!known) {
            s_ParkedSpeed = 0.0f;
            s_ParkedGait = s_ParkedCandidate = s_ParkedCandidateFrames = 0;
        } else if (nowMs > s_ParkedMs) {
            const float dx = s_ParkedMtx[3] - fromX, dz = s_ParkedMtx[11] - fromZ;
            const float moved = std::sqrt(dx * dx + dz * dz);
            const float speed = moved * 1000.0f / static_cast<float>(nowMs - s_ParkedMs);
            if (moved < 2.0f)   /* verder in een beeld : verplaatst, niet gelopen */
                s_ParkedSpeed += ((speed < 20.0f ? speed : 20.0f) - s_ParkedSpeed) * 0.1f;
        }
        s_ParkedMs = nowMs;

        const bool appeared = s_Parked.Place(s_ParkedMtx);
        /* Een andere gang moet even aanhouden : anders begint de reeks steeds opnieuw. */
        const int gait = GaitOf(s_ParkedSpeed);
        s_ParkedCandidateFrames = gait == s_ParkedCandidate ? s_ParkedCandidateFrames + 1 : 0;
        s_ParkedCandidate = gait;
        const bool change = gait != s_ParkedGait && s_ParkedCandidateFrames >= 8;
        if (change)
            s_ParkedGait = gait;
        if (appeared)
            s_ParkedRejoinAt = s_Parked.m_Frames + 30;
        const bool rejoin = s_ParkedRejoinAt != 0 && s_Parked.m_Frames >= s_ParkedRejoinAt;
        if (rejoin)
            s_ParkedRejoinAt = 0;
        if (change || appeared || rejoin)
            s_Parked.Play(Gaits[s_ParkedGait]);
    }

    void RemoveAll(bool deleteActors) {
        s_Ridden.ClearAll(deleteActors);
        s_HasRel = false;
        s_RejoinAt = 0;
        s_Sequence = "Wait";
    }

}
