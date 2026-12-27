#include "horse.hpp"

#include "anim_state.hpp"
#include "config.hpp"
#include "game.hpp"
#include "horse_follow.hpp"
#include "leftovers.hpp"
#include "parked.hpp"
#include "session.hpp"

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

        /* Paarden, zadels en teugels ; manen heten Horse_Link_Mane*. */
        bool IsHorseName(const char* name) { return std::strncmp(name, "GameRomHorse", 12) == 0; }
        bool IsHorsePart(const char* name) { return IsHorseName(name) || std::strncmp(name, "Horse_Link_Mane", 15) == 0; }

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
            if (body == BodyHorse && coat < CoatEpona) {
                const int frame = CollarOf(actor);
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
            coop::game::ForEachNamedActor(IsHorsePart, ScanParts, &p);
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
            coop::game::ForEachNamedActor(IsHorseName, ScanBody, &b);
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
        Own s_Second {};                /* tweede losse paard, alleen zolang het geladen is */
        std::uintptr_t s_Under = 0;     /* paard dat nu onder Link zit */
        Look s_LastLook {};             /* blijft na het laden */
        std::uint32_t s_DeadId = 0;
        Parked s_LocalParked {};        /* laatst doorgegeven */
        Parked s_Spot {};               /* laatste plek van het eigen paard, ook als het niet geladen is ; m_Stage : waar */
        coop::horse_follow::Watch s_Watch;
        float s_LoggedMtx[12] = {};
        std::uint64_t s_LoggedAt = 0;
        int s_ParkedLogs = 0;
        constexpr int MaxParkedLogs = 200;

        void Remember(std::uintptr_t actor, const Look& look) {
            const std::uint32_t id = coop::game::GetActorId(actor);
            if (s_Own.m_Actor != 0 && s_Own.m_Actor != actor)
                s_Second = s_Own;
            else if (s_Second.m_Actor == actor)
                s_Second = Own {};
            s_Own = Own {};
            if (id != 0 && id == s_DeadId)
                return;     /* Link kan nog even op het dode paard zitten */
            s_LastLook = look;
            if (id != 0)
                s_Own = Own { actor, id, coop::game::ReadLoadedStage().m_Revision, look };
        }

        bool StillThere(const Own& own, std::uint64_t stageRevision) {
            std::uint32_t coat = 0;
            return own.m_Actor != 0 && stageRevision != 0 && own.m_Stage == stageRevision
                && coop::game::IsActorListed(own.m_Actor) && coop::game::GetActorId(own.m_Actor) == own.m_Id
                && BodyOf(coop::game::GetActorName(own.m_Actor), coat) == own.m_Look.m_Body;
        }
        bool OwnStillThere(std::uint64_t stageRevision) { return StillThere(s_Own, stageRevision); }

        void CheckLife() {
            int life = 0;
            if (s_Own.m_Actor == 0 || !coop::game::GetActorLifeValue(s_Own.m_Actor, life))
                return;
            if (life > 0) {
                if (!s_Own.m_LifeKnown && s_ParkedLogs++ < MaxParkedLogs)
                    Logging.Log("[botw-coop] eigen paard : leven %d", life);
                s_Own.m_LifeKnown = true;
            } else if (s_Own.m_LifeKnown) {
                Logging.Log("[botw-coop] eigen paard : dood (leven %d)", life);
                s_DeadId = s_Own.m_Id;
                s_Own = Own {};
                s_LastLook = Look {};
                s_Spot = Parked {};
            }
        }

        bool Tacked(const Look& l) { return l.m_Saddle != 0 && l.m_Reins != 0; }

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
            if (s_LastLook.m_Body == BodyNone || !Tacked(s_LastLook))
                return;
            AgainScan s {};
            coop::game::ForEachNamedActor(IsHorseName, ScanAgain, &s);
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
            if (s_ParkedLogs++ < MaxParkedLogs)
                Logging.Log("[botw-coop] eigen paard : teruggevonden aan zijn uiterlijk");
        }

        /* Een paard dat van de speler is zonder dat hij er deze keer op zat. m_Id 0 : zoek een Epona, die komt alleen uit zijn amiibo. */
        struct OwnScan {
            std::uint32_t m_Id;
            std::uintptr_t m_Not;
            std::uintptr_t m_Actor;
        };

        bool ScanOwn(const coop::game::ActorInfo& info, void* user) {
            auto& s = *static_cast<OwnScan*>(user);
            std::uint32_t coat = 0;
            if (info.m_Actor == s.m_Not || coop::game::GetActorId(info.m_Actor) == s_DeadId || BodyOf(info.m_Name, coat) == BodyNone || coop::game::GetActorState(info.m_Actor) != 1
                || (s.m_Id != 0 ? coop::game::GetActorId(info.m_Actor) != s.m_Id : coat != CoatEpona))
                return false;
            s.m_Actor = info.m_Actor;
            return true;
        }

        /* Twee keer hetzelfde uiterlijk gemeten : het zadel komt soms later dan het paard. */
        struct Sight {
            std::uintptr_t m_Actor = 0;
            Look m_Look;
            bool Sure(std::uintptr_t actor, Look& look) {
                std::uint32_t coat = 0;
                const std::uint32_t body = BodyOf(coop::game::GetActorName(actor), coat);
                look = LookOf(actor, body, coat);
                const bool same = actor == m_Actor && look == m_Look;
                m_Actor = actor;
                m_Look = look;
                return same;
            }
        };

        /* true : het paard van het spel zelf is gevonden, dan hoeft FindAgain niet meer. */
        bool AdoptLastRidden() {
            OwnScan s { coop::game::LastRiddenHorseId(), 0, 0 };
            if (!coop::config::g_LooseHorses || s.m_Id == 0 || s.m_Id == s_DeadId)
                return false;
            coop::game::ForEachListedActor(ScanOwn, &s);
            if (s.m_Actor == 0)
                return false;
            static Sight s_Sight;
            Look look;
            if (s_Sight.Sure(s.m_Actor, look)) {
                Remember(s.m_Actor, look);
                if (s_ParkedLogs++ < MaxParkedLogs)
                    Logging.Log("[botw-coop] eigen paard : het spel zegt dat dit het onze is (lijf %u vacht %u)", look.m_Body, look.m_Coat);
            }
            return true;
        }

        void MeasureSecond(bool ready) {
            const auto stage = coop::game::ReadLoadedStage();
            Parked p {};
            p.m_StageRevision = stage.m_Revision;
            if (ready && StillThere(s_Second, stage.m_Revision)) {
                int life = 0;
                const bool known = coop::game::GetActorLifeValue(s_Second.m_Actor, life), dead = known && life <= 0 && s_Second.m_LifeKnown;
                s_Second.m_LifeKnown |= known && life > 0;
                const int state = coop::game::GetActorState(s_Second.m_Actor);
                if (dead) {
                    s_DeadId = s_Second.m_Id;
                    s_Second = Own {};
                }
                /* Bij het opstappen gemeld tot HORS het overneemt, zoals het eerste. */
                else if ((state == 1 || state == 2) && (s_Second.m_Actor != s_Under || s_Sent.m_Look.m_Body == BodyNone)) {
                    p.m_Look = s_Second.m_Look;
                    coop::game::GetActorMtx(s_Second.m_Actor, p.m_Mtx);
                }
            } else {
                s_Second = Own {};
                /* Zonder eigen paard kan die Epona het eigen paard zelf zijn, dat zo terugkomt : dan stond hij er dubbel. */
                if (OwnScan s { 0, s_Own.m_Actor, 0 }; ready && s_Under == 0 && s_Own.m_Actor != 0 && s_LocalFrames % (ScanEvery * 20) == ScanEvery) {
                    coop::game::ForEachListedActor(ScanOwn, &s);
                    static Sight s_Sight;
                    if (Look look; s.m_Actor != 0 && s_Sight.Sure(s.m_Actor, look))
                        s_Second = Own { s.m_Actor, coop::game::GetActorId(s.m_Actor), stage.m_Revision, look };
                }
            }
            static std::uint32_t s_Body = BodyNone;
            if (p.m_Look.m_Body != s_Body && s_ParkedLogs++ < MaxParkedLogs)
                Logging.Log("[botw-coop] tweede paard : %s (%.2f, %.2f, %.2f)", p.m_Look.m_Body == BodyNone ? "weg of bereden" : "staat op",
                    static_cast<double>(p.m_Mtx[3]), static_cast<double>(p.m_Mtx[7]), static_cast<double>(p.m_Mtx[11]));
            s_Body = p.m_Look.m_Body;
            g_LocalSecond.Store(p);
        }

        float SpotDistanceSq() {
            coop::game::PlayerState st;
            if (!coop::game::ReadPlayer(st))
                return 1e12f;
            const float x = s_Spot.m_Mtx[3] - st.m_Pos[0], y = s_Spot.m_Mtx[7] - st.m_Pos[1], z = s_Spot.m_Mtx[11] - st.m_Pos[2];
            return x * x + y * y + z * z;
        }

        void MeasureParked(bool ready, bool riding) {
            const auto stage = coop::game::ReadLoadedStage();
            if (!ready || stage.m_Revision == 0) {
                s_Own = Own {};
                s_Watch.Loading();
            } else {
                if (!OwnStillThere(stage.m_Revision))
                    s_Own = Own {};
                CheckLife();
                /* Actief, of op afstand in slaap gevallen. */
                const int state = s_Own.m_Actor != 0 ? coop::game::GetActorState(s_Own.m_Actor) : 0;
                if (state == 1 || state == 2) {
                    s_Spot.m_Look = s_Own.m_Look;
                    std::memcpy(s_Spot.m_Stage, stage.m_Key, sizeof(s_Spot.m_Stage));
                    coop::game::GetActorMtx(s_Own.m_Actor, s_Spot.m_Mtx);
                    s_Watch.Seen();
                } else if (!riding) {
                    if (s_Own.m_Actor == 0 && s_LocalFrames % (ScanEvery * 20) == 0 && !AdoptLastRidden())
                        FindAgain();
                    if (s_Spot.m_Look.m_Body != BodyNone && std::strcmp(s_Spot.m_Stage, stage.m_Key) == 0
                        && !s_Watch.Keep(Tacked(s_Spot.m_Look), SpotDistanceSq()))
                        s_Spot = Parked {};
                }
            }
            /* Bij het opstappen blijft het gemeld tot HORS het overneemt : zo is er geen gat. */
            Parked p {};
            p.m_StageRevision = stage.m_Revision;
            if (s_Spot.m_Look.m_Body != BodyNone && s_Sent.m_Look.m_Body == BodyNone && std::strcmp(s_Spot.m_Stage, stage.m_Key) == 0) {
                p.m_Look = s_Spot.m_Look;
                std::memcpy(p.m_Mtx, s_Spot.m_Mtx, sizeof(p.m_Mtx));
            }
            const bool changed = p.m_Look.m_Body != s_LocalParked.m_Look.m_Body;
            const bool walked = p.m_Look.m_Body != BodyNone && s_LocalFrames - s_LoggedAt >= 150 && coop::horse_follow::DistanceSq(p.m_Mtx, s_LoggedMtx) > 25.0f;
            if ((changed || walked) && s_ParkedLogs++ < MaxParkedLogs) {
                Logging.Log("[botw-coop] achtergelaten paard : %s (%.2f, %.2f, %.2f)",
                    p.m_Look.m_Body == BodyNone ? (riding ? "opgestapt" : "weg") : changed ? "staat op" : "loopt, nu op",
                    static_cast<double>(p.m_Mtx[3]), static_cast<double>(p.m_Mtx[7]), static_cast<double>(p.m_Mtx[11]));
                std::memcpy(s_LoggedMtx, p.m_Mtx, sizeof(s_LoggedMtx));
                s_LoggedAt = s_LocalFrames;
            }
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
            bool m_MayPause = false;            /* LOD-stand voor het klaarzetten (KeepCalculating) */
        };

        /* Ook de naam : is het adres hergebruikt, dan blijven we van dat andere acteur af (zoals het eigen paard). */
        bool IsOurs(const Part& p) {
            return p.m_Name != nullptr && coop::leftovers::Is(p.m_Actor, p.m_Id, p.m_Name->m_Text);
        }

        constexpr int MaxFailures = 5;
        constexpr std::uint64_t SettleFrames = 40;      /* nieuw tuig zo lang onder de grond : tot na de tweede start (Rejoin, 30) en het overvloeien */
        constexpr float SettleDepth = 30.0f;
        constexpr std::uint64_t MinChangeFrames = 30;   /* zo lang minstens tussen twee keer wisselen van uiterlijk */

        /* Het paard van de partner, van losse onderdelen : onder de pop en achtergelaten hetzelfde model. */
        struct Model {
            Part m_Parts[SlotCount] {};
            Part m_Old[SlotCount] {};           /* vorig zadel, tuig of manen : blijft staan tot het nieuwe zichtbaar is */
            std::uint64_t m_Frames = 0;
            std::uint64_t m_ChangedAt = 0;
            Look m_Shown {};

            void Clear(Part& p, bool deleteActor) {
                if (p.m_State == State::Requested)
                    coop::game::CancelActorRequest(p.m_Handle);
                if (deleteActor && IsOurs(p)) {
                    coop::game::DeleteActor(p.m_Actor);
                    Logging.Log("[botw-coop] paard van de partner : \"%s\" weggehaald", p.m_Name->m_Text);
                } else if (deleteActor && p.m_Actor != 0 && p.m_Name != nullptr)
                    coop::leftovers::Add(p.m_Actor, p.m_Id, p.m_Name->m_Text);
                p = Part {};
            }

            void ClearAll(bool deleteActors) {
                for (Part& p : m_Parts)
                    Clear(p, deleteActors);
                for (Part& p : m_Old)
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
                for (Part& p : m_Old)
                    Clear(p, true);
            }

            void Fail(Part& p, const char* why) {
                coop::leftovers::Add(p.m_Actor, p.m_Id, p.m_Name->m_Text);
                p.m_Actor = 0;
                p.m_Since = m_Frames;
                p.m_RetryAfter = 150ull << p.m_Failures;   /* 5, 10, 20, 40 s, zoals vehicle.cpp */
                p.m_State = ++p.m_Failures >= MaxFailures ? State::GaveUp : State::Failed;
                Logging.Log("[botw-coop] paard van de partner : \"%s\" %s (mislukking %d/%d)", p.m_Name->m_Text, why, p.m_Failures, MaxFailures);
            }

            void SetLook(const Look& look) {
                if (look == m_Shown || (m_Shown.m_Body != BodyNone && m_Frames - m_ChangedAt < MinChangeFrames))
                    return;
                bool sameBody = true;
                for (int k = 0; k < SlotCount; k++) {
                    char text[32];
                    ShownName(k, look, text);
                    Part& p = m_Parts[k];
                    Part& old = m_Old[k];
                    if (!sameBody)
                        Clear(old, true);
                    if (p.m_Name != nullptr && std::strcmp(p.m_Name->m_Text, text) == 0)
                        continue;
                    if (k == SlotBody)
                        sameBody = false;       /* een ander paard : alles in een keer weg */
                    const Name* const name = text[0] != '\0' ? FindName(text) : nullptr;
                    const bool available = name != nullptr && !name->m_Missing;
                    if (available && old.m_Name == name) {
                        Clear(p, true);         /* toch weer het oude : dat staat er nog */
                        p = old;
                        old = Part {};
                        continue;
                    }
                    if (available && sameBody && p.m_State == State::Alive && old.m_Actor == 0) {
                        old = p;
                        old.m_Handle = coop::game::ActorHandle {};
                        p = Part {};
                    }
                    Clear(p, true);
                    if (!available)
                        Clear(old, true);
                    p.m_Name = name;
                    p.m_State = available ? State::Idle : State::None;
                }
                m_Shown = look;
                m_ChangedAt = m_Frames;
            }

            bool Update(Part& p, const float world[12], bool& requested);

            /* Manen, zadel en teugels pas als het lijf er staat : anders zweeft er een los zadel. true : er kwam iets bij. */
            bool Place(const float world[12]) {
                bool requested = false, appeared = false;
                float below[12];
                std::memcpy(below, world, sizeof(below));
                below[7] -= SettleDepth;
                for (int k = 0; k < SlotCount; k++) {
                    Part& p = m_Parts[k];
                    Part& old = m_Old[k];
                    if (k != SlotBody && m_Parts[SlotBody].m_State != State::Alive) {
                        Hide(p);
                        Clear(old, true);
                        continue;
                    }
                    if (old.m_Actor == 0) {
                        appeared |= Update(p, world, requested);
                        continue;
                    }
                    /* Wisselen : het nieuwe wacht onder de grond (daar mag het spel hem niet stilzetten), het oude loopt mee. */
                    const bool settled = p.m_State == State::Alive && m_Frames - p.m_Since >= SettleFrames;
                    appeared |= Update(p, settled ? world : below, requested);
                    if (p.m_State == State::Alive && p.m_Missing == 0) {
                        if (!settled)
                            coop::game::KeepCalculating(p.m_Actor, &p.m_MayPause);
                        else if (p.m_MayPause)
                            coop::game::AllowPause(p.m_Actor);
                    }
                    const bool here = IsOurs(old) && coop::game::GetActorState(old.m_Actor) != 3;
                    if (here)
                        coop::game::SetActorMtx(old.m_Actor, world);
                    old.m_Missing = here ? 0 : old.m_Missing + 1;
                    if ((settled && p.m_State == State::Alive && p.m_Missing == 0) || p.m_State == State::GaveUp
                        || old.m_Missing > coop::leftovers::MissingFrames)
                        Clear(old, true);
                }
                return appeared;
            }

            void Play(const char* sequence) {
                for (const Part& p : m_Parts)
                    if (p.m_State == State::Alive && p.m_Missing == 0)
                        coop::game::PlayActorSequence(p.m_Actor, sequence);
                for (const Part& p : m_Old)
                    if (p.m_Actor != 0 && p.m_Missing == 0)
                        coop::game::PlayActorSequence(p.m_Actor, sequence);
            }
        };

        /* Statisch : het spel schrijft in de poignees tot de acteurs klaar zijn (game.hpp). */
        Model s_Horse;

        std::uint64_t s_RejoinAt = 0;       /* tweede gezamenlijke start : een net gemaakt acteur negeert soms de eerste */
        Pose s_Want {};
        Parked s_ParkedWant {};
        float s_Rel[12] = {};
        bool s_HasRel = false;
        const char* s_Sequence = "Wait";    /* speelt nu */

        coop::parked::Gate s_Gate;
        coop::horse_follow::Glide s_Glide;  /* achtergelaten */
        std::uint64_t s_GlideMs = 0;        /* ontvangst van de laatste plek in s_Glide */
        float s_At[12] = {};                /* getoonde plek */
        bool s_HasAt = false;
        bool s_OnRide = false;              /* getoond onder de ruiter */
        bool s_Placed = false;              /* dit beeld al door OnFramePuppet geplaatst */
        int s_BlendFrames = 0;
        std::uint64_t s_HoldUntilMs = 0;
        float s_ParkedSpeed = 0.0f;
        int s_ParkedCandidate = 0, s_ParkedCandidateFrames = 0;
        float s_LoggedAtMtx[12] = {};
        int s_ShownLogs = 0;

        constexpr int BlendFrames = 8;              /* van de losse plek naar onder de ruiter */
        constexpr std::uint64_t HoldMs = 1000;      /* tussen losgelaten en bereden (of andersom) : blijven staan */

        void LogShown(const char* what) {
            if (s_ShownLogs++ < 200)
                Logging.Log("[botw-coop] paard van de partner : %s (%.2f, %.2f, %.2f)", what,
                    static_cast<double>(s_At[3]), static_cast<double>(s_At[7]), static_cast<double>(s_At[11]));
            std::memcpy(s_LoggedAtMtx, s_At, sizeof(s_LoggedAtMtx));
        }

        /* true : er kwam een onderdeel bij. */
        bool Show(const Look& look, const float (&world)[12]) {
            s_Horse.SetLook(look);
            std::memcpy(s_At, world, sizeof(s_At));
            s_HasAt = true;
            s_HoldUntilMs = coop::clock::NowMs() + HoldMs;
            return s_Horse.Place(s_At);
        }

        void Forget() {
            s_HasAt = s_OnRide = s_Placed = false;
            s_RejoinAt = 0;
            s_Sequence = "Wait";
        }

        void Play(const char* sequence) {
            s_Sequence = sequence;
            s_Horse.Play(sequence);
        }

        /* Een onderdeel erbij : nu en over een seconde alles samen opnieuw. */
        bool Rejoin(bool appeared) {
            if (appeared)
                s_RejoinAt = s_Horse.m_Frames + 30;
            else if (s_RejoinAt == 0 || s_Horse.m_Frames < s_RejoinAt)
                return false;
            else
                s_RejoinAt = 0;
            return true;
        }

        /* Drempels van remote_actor.cpp (WantedSequence, schatting). */
        constexpr const char* Gaits[] = { "Wait", "G1", "G2", "G3", "Top" };
        int GaitOf(float speed) { return speed < 0.5f ? 0 : speed < 3.6f ? 1 : speed < 8.0f ? 2 : speed < 12.3f ? 3 : 4; }

        /* Reeks waarin alleen de ruiter iets doet. */
        bool RiderOnly(const char* rider) {
            if (rider != nullptr)
                for (const char* own : { "HorseCut", "HorseCharge", "HorseAim", "HorseShot", "HorseThrow", "HorseToss", "HorseEquip" })
                    if (std::strncmp(rider, own, std::strlen(own)) == 0)
                        return true;
            return false;
        }

        /* Reeks van het paard bij die van de ruiter, met of zonder iets van zijn bovenlijf erachter ("HorseG2_S"). Slaan, richten, gooien en
           wapens pakken zeggen niets over de gang : dan kiest de snelheid, met wat ruimte rond de grens. Al het andere laat het paard doorlopen. */
        const char* HorseSequence(const char* rider, float speed) {
            struct Pair { const char* m_Rider; const char* m_Horse; };
            constexpr Pair Pairs[] = {
                { "HorseWait", "Wait" }, { "HorseG1", "G1" }, { "HorseG2", "G2" }, { "HorseG3", "G3" }, { "HorseTop", "Top" },
                { "HorseJump3", "Jump3" }, { "HorseJump3S", "Jump3S" }, { "HorseJumpT", "JumpT" }, { "HorseJumpTS", "JumpTS" },
                { "HorseRear", "Rear" }, { "HorseCrash", "Crash" }, { "HorseSlip", "Slip" }, { "HorseRodeo", "Rodeo" },
                { "HorseBack", "Back" },
                { "HorseG1L", "G1L" }, { "HorseG1R", "G1R" }, { "HorseG2L", "G2L" }, { "HorseG2R", "G2R" },
                { "HorseG3L", "G3L" }, { "HorseG3R", "G3R" }, { "HorseTopL", "TopL" }, { "HorseTopR", "TopR" },
            };
            if (rider != nullptr)
                for (const Pair& p : Pairs)
                    if (const std::size_t n = std::strlen(p.m_Rider); std::strncmp(rider, p.m_Rider, n) == 0 && (rider[n] == '\0' || rider[n] == '_'))
                        return p.m_Horse;
            if (const int gait = GaitOf(speed * 0.93f); RiderOnly(rider) && gait == GaitOf(speed * 1.07f))
                return Gaits[gait];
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
                        Logging.Log("[botw-coop] paard van de partner : \"%s\" GEMAAKT na %lu frames", p.m_Name->m_Text, m_Frames - p.m_Since);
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
                        Logging.Log("[botw-coop] paard van de partner : \"%s\" even niet te vinden", p.m_Name->m_Text);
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

    std::uintptr_t OwnActor(std::uint32_t& id) {
        id = s_Own.m_Id;
        return OwnStillThere(coop::game::ReadLoadedStage().m_Revision) ? s_Own.m_Actor : 0;
    }

    bool HasTack(std::uintptr_t actor) {
        const Look l = LookOf(actor, BodyNone, 0);
        return l.m_Saddle != 0 || l.m_Reins != 0;
    }

    int CollarOf(std::uintptr_t actor) {
        return coop::game::CanReadMemory(actor + Horse_CollarType, sizeof(std::int32_t)) ? *reinterpret_cast<const std::int32_t*>(actor + Horse_CollarType) : -1;
    }

    static bool s_OnHorse = false;   /* een gemiste meting telt niet : pas na een paar achter elkaar is het paard echt weg */
    bool OnHorse() { return s_OnHorse; }

    void OnFrameLocal() {
        if (++s_LocalFrames % ScanEvery != 0)
            return;
        const Look before = s_Sent.m_Look;
        Pose now {};
        std::uintptr_t actor = 0;
        const bool ready = coop::game::IsWorldReady(), riding = coop::anim_state::Local() == coop::anim_state::Horse;
        s_Under = 0;
        if (!ready || !riding) {
            s_Sent = Pose {};
            s_CandidateScans = s_Misses = 0;
            s_OnHorse = false;
        } else if (Measure(now, actor)) {
            s_Misses = 0;
            s_Under = actor;
            s_OnHorse = true;
            if (now.m_Look != s_Candidate) {
                s_Candidate = now.m_Look;
                s_CandidateScans = 0;
            }
            if (++s_CandidateScans >= SettleScans)
                s_Sent.m_Look = now.m_Look;
            else if (s_Sent.m_Look.m_Body == BodyNone && s_Own.m_Actor == actor && coop::game::GetActorId(actor) == s_Own.m_Id)
                s_Sent.m_Look = s_Own.m_Look;   /* weer op hetzelfde paard : meteen te zien */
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
            s_OnHorse = false;
        }
        if (s_Sent.m_Look != before && s_LocalLogs++ < 40) {
            const Look& l = s_Sent.m_Look;
            Logging.Log("[botw-coop] paard : lijf %u vacht %u manen %u zadel %u teugels %u, plek t.o.v. Link (%.2f, %.2f, %.2f)",
                l.m_Body, l.m_Coat, l.m_Mane, l.m_Saddle, l.m_Reins, static_cast<double>(s_Sent.m_Rel[3]),
                static_cast<double>(s_Sent.m_Rel[7]), static_cast<double>(s_Sent.m_Rel[11]));
        }
        g_Local.Store(s_Sent);
        MeasureParked(ready, riding);
        if (coop::config::g_LooseHorses)
            MeasureSecond(ready);
    }

    void ForgetRemote() {
        g_Remote.Store(Pose {});
        g_RemoteParked.Store(Parked {});
        g_RemoteSecond.Store(Parked {});
    }

    void ReceiveParked(const Parked& p, bool second) {
        auto& remote = second ? g_RemoteSecond : g_RemoteParked;
        /* "Weg" geldt voor de scene waar hij nu is : zijn paard buiten blijft staan als hij een schrijn in gaat. */
        Parked last;
        if (p.m_Look.m_Body == BodyNone && TryRead(remote, last) && last.m_Look.m_Body != BodyNone
            && last.m_From == p.m_From && std::strcmp(last.m_Stage, p.m_Stage) != 0)
            return;
        remote.Store(p);
    }

    bool OnFramePuppet(const float puppetMtx[12], const char* riderSequence, bool restart, float speed) {
        TryRead(g_Remote, s_Want);
        if (s_Want.m_Look.m_Body == BodyNone) {
            s_HasRel = false;
            return false;
        }
        Smooth(s_Rel, s_Want.m_Rel, s_HasRel, 1.0f, 0.3f);
        float world[12];
        Compose(puppetMtx, s_Rel, world);
        const bool mounted = !s_OnRide;
        if (mounted) {
            s_OnRide = true;
            s_BlendFrames = s_HasAt && coop::horse_follow::DistanceSq(s_At, world) < coop::horse_follow::FarM * coop::horse_follow::FarM ? BlendFrames : 0;
        }
        if (s_BlendFrames > 0) {
            float mixed[12];
            coop::rune_stream::Mix(s_At, world, 1.0f / static_cast<float>(s_BlendFrames--), mixed);
            std::memcpy(world, mixed, sizeof(world));
        }
        const bool rejoin = Rejoin(Show(s_Want.m_Look, world));
        s_Placed = true;
        if (mounted)
            LogShown("bereden");

        const char* const sequence = HorseSequence(riderSequence, speed);
        /* Een slag of schot van de ruiter laat het paard gewoon doorlopen ; zijn eigen beweging begint samen met die van de ruiter. */
        restart = restart && riderSequence != nullptr && std::strncmp(riderSequence, "Horse", 5) == 0 && !RiderOnly(riderSequence);
        if (std::strcmp(sequence, s_Sequence) != 0 || restart || rejoin)
            Play(sequence);
        return rejoin;
    }

    /* Het tweede losse paard : eigen model, loopt zelf van plek naar plek. */
    static void OnFrameSecond() {
        static Model s_Model;                       /* statisch, zie s_Horse */
        static coop::parked::Gate s_SecondGate;
        static coop::horse_follow::Glide s_SecondGlide;
        static Parked s_SecondWant {};
        static std::uint64_t s_SecondMs = 0, s_PlayAt = 0;
        static bool s_Shown = false;
        static float s_Speed = 0.0f;
        static int s_Gait = 0, s_Next = 0, s_NextFrames = 0;

        s_Model.m_Frames++;
        const auto world = s_SecondGate.Check();
        if (world == coop::parked::World::Out || world == coop::parked::World::Loading) {
            s_Model.ClearAll(world == coop::parked::World::Loading);
            s_Shown = false;
            return;
        }
        if (world != coop::parked::World::Ready)
            return;
        TryRead(g_RemoteSecond, s_SecondWant);
        const Parked& p = s_SecondWant;
        if (!s_SecondGate.Near(p.m_Look.m_Body != BodyNone, coop::session::g_Remote.IsActive() && p.m_From == coop::session::g_Remote.Id()
                && std::strcmp(p.m_Stage, coop::game::ReadLoadedStage().m_Key) == 0, p.m_Mtx)) {
            if (s_Shown)
                Logging.Log("[botw-coop] tweede paard van de partner : niet meer te zien");
            s_Model.HideAll();
            s_Shown = false;
            return;
        }
        const std::uint64_t nowMs = coop::clock::NowMs();
        if (!s_Shown) {
            s_SecondGlide.Reset(p.m_Mtx);
            s_SecondMs = s_PlayAt = 0;
            s_Speed = 0.0f;
            s_Gait = s_Next = s_NextFrames = 0;
            s_Shown = true;
            Logging.Log("[botw-coop] tweede paard van de partner : staat op (%.2f, %.2f, %.2f)", static_cast<double>(p.m_Mtx[3]),
                static_cast<double>(p.m_Mtx[7]), static_cast<double>(p.m_Mtx[11]));
        }
        if (p.m_TimeMs != s_SecondMs) {
            s_SecondMs = p.m_TimeMs;
            s_SecondGlide.Push(p.m_Mtx, nowMs);
        }
        float at[12];
        s_Speed += (s_SecondGlide.At(nowMs, at) - s_Speed) * 0.2f;
        s_Model.SetLook(p.m_Look);
        bool start = s_Model.Place(at);
        /* Een net gemaakt onderdeel : nu en over een seconde alles samen, zoals Rejoin. */
        if (start)
            s_PlayAt = s_Model.m_Frames + 30;
        else if (s_PlayAt != 0 && s_Model.m_Frames >= s_PlayAt) {
            s_PlayAt = 0;
            start = true;
        }
        const int gait = GaitOf(s_Speed);
        s_NextFrames = gait == s_Next ? s_NextFrames + 1 : 0;
        s_Next = gait;
        if (gait != s_Gait && s_NextFrames >= 8) {
            s_Gait = gait;
            start = true;
        }
        if (start)
            s_Model.Play(Gaits[s_Gait]);
    }

    void OnFrameParked() {
        if (coop::config::g_LooseHorses)
            OnFrameSecond();
        s_Horse.m_Frames++;
        const auto world = s_Gate.Check();
        if (world == coop::parked::World::Out || world == coop::parked::World::Loading) {
            s_Horse.ClearAll(world == coop::parked::World::Loading);
            Forget();
            return;
        }
        if (s_Placed) {
            s_Placed = false;
            s_Gate.Hold();
            return;
        }
        if (world != coop::parked::World::Ready)
            return;

        TryRead(g_RemoteParked, s_ParkedWant);
        TryRead(g_Remote, s_Want);
        const Parked& p = s_ParkedWant;
        const bool riding = s_Want.m_Look.m_Body != BodyNone, active = coop::session::g_Remote.IsActive();
        /* Zichtbaar alleen als p een paard meldt : bij lijf 0 is de matrix leeg en mag hij nooit op een acteur komen. */
        const bool parked = p.m_Look.m_Body != BodyNone && !riding;
        if (!s_Gate.Near(parked, active && p.m_From == coop::session::g_Remote.Id()
                && std::strcmp(p.m_Stage, coop::game::ReadLoadedStage().m_Key) == 0, p.m_Mtx)) {
            if (s_HasAt && active && !parked && coop::clock::NowMs() < s_HoldUntilMs) {
                /* Tussen twee meldingen, of de pop is even weg : het paard blijft staan. */
                s_Gate.Hold();
                s_Horse.Place(s_At);
                return;
            }
            if (s_HasAt)
                LogShown("niet meer te zien, het laatst op");
            /* Het uiterlijk en de mislukkingen blijven onthouden : anders remt niets het herhaald aanmaken. */
            s_Horse.HideAll();
            Forget();
            return;
        }

        const std::uint64_t nowMs = coop::clock::NowMs();
        const bool placed = s_HasAt && !s_OnRide;
        if (!placed) {
            s_Glide.Reset(s_HasAt ? s_At : p.m_Mtx);
            s_GlideMs = 0;
            s_OnRide = false;
            s_ParkedSpeed = 0.0f;
            s_ParkedCandidate = s_ParkedCandidateFrames = 0;
        }
        if (p.m_TimeMs != s_GlideMs) {
            s_GlideMs = p.m_TimeMs;
            s_Glide.Push(p.m_Mtx, nowMs);
        }
        float at[12];
        s_ParkedSpeed += (s_Glide.At(nowMs, at) - s_ParkedSpeed) * 0.2f;
        const bool rejoin = Rejoin(Show(p.m_Look, at));
        if (!placed)
            LogShown("staat los op");
        else if (s_Horse.m_Frames % 300 == 0 && coop::horse_follow::DistanceSq(s_At, s_LoggedAtMtx) > 25.0f)
            LogShown("loopt los, nu op");

        /* Een andere gang moet even aanhouden : anders begint de reeks steeds opnieuw. */
        const int gait = GaitOf(s_ParkedSpeed);
        s_ParkedCandidateFrames = gait == s_ParkedCandidate ? s_ParkedCandidateFrames + 1 : 0;
        s_ParkedCandidate = gait;
        const bool change = std::strcmp(Gaits[gait], s_Sequence) != 0 && s_ParkedCandidateFrames >= 8;
        if (change || rejoin)
            Play(change ? Gaits[gait] : s_Sequence);
    }

    void RemoveAll(bool deleteActors) {
        /* Met de pop weg blijft het paard hoogstens HoldMs staan (OnFrameParked) ; is de wereld gewist, dan alleen vergeten. */
        s_HasRel = false;
        if (!deleteActors) {
            s_Horse.ClearAll(false);
            Forget();
        }
    }

}
