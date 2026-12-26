#pragma once

#include "anim_state.hpp"

#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstring>

/*
 * De regels van een minigame met poorten, zonder spel te testen : tools/test_minigame_rules.cpp. Een baan is alleen een tabel
 * (minigame_courses.hpp) ; schildsurfen, zweefrace en klimrace gebruiken dezelfde code.
 */
namespace coop::minigame_rules {

    /* Hoe Link door een poort moet. */
    enum class Way : std::uint8_t {
        Slide,   /* op het schild of te voet, niet met het zweefdoek */
        Fly,     /* met het zweefdoek, of vallend */
        Climb,   /* klimmen, lopen, springen ; geen zweefdoek */
        Shoot,   /* geen poorten : boogschieten op een vaste plek (minigame_archery), m_LimitMs is de speeltijd en m_Off hoe ver hij weg mag */
    };

    struct Gate {
        float m_Pos[3];        /* midden, op de grond (Fly : midden van de ring) */
        float m_Half;          /* halve breedte die telt ; Climb : straal */
        bool m_Wall = false;   /* Climb : midden op de wand, hier kan Link niet neergezet worden */
        float m_Rest = 0.0f;   /* Fly : zover eromheen staat een platform, daar mag hij landen en te voet door de poort */
    };

    struct Post { float m_Pos[3]; };

    /* Afzetting : palen links en rechts van de baan, om en om (links, rechts, links ...). Zonder tabel rekent minigame_track_rules ze uit
       langs de lijn tussen de poorten : genoeg voor een baan op een eigen of vlakke ondergrond. m_Half 0 : geen afzetting. */
    struct Edge {
        const char* m_Actor = "";
        float m_Half = 0.0f;           /* zover van het midden */
        float m_Step = 24.0f;          /* zover uit elkaar, langs de baan */
        float m_Up = 0.0f;             /* zoveel hoger dan de lijn (de rand van een halfpipe) */
        const Post* m_Posts = nullptr;
        int m_Count = 0;
    };

    /* Bord en spelleider bij de start, en de spelleider bij de finish. */
    struct Spots { float m_Sign[3], m_Host[3], m_End[3]; };

    /* Een baan die wij zelf neerzetten (minigame_ramp) in plaats van een stuk landschap. */
    struct Own {
        const char* m_Track;           /* naam in tools/tracks.json */
        float m_FinishLift;            /* zoals m_GateLift, voor de finish */
        Spots m_Spots;
    };

    struct Course {
        const char* m_Id;
        Way m_Way;
        float m_Start[3];
        float m_Yaw;           /* kijkrichting bij de start (rad), 0 : +Z, pi/2 : +X */
        const Gate* m_Gates;   /* de laatste is de finish */
        int m_Count;
        float m_Drop;          /* zover onder de laagste van de vorige en de volgende poort : gevallen */
        float m_Off;           /* zover naast de lijn tussen die twee : buiten de baan */
        std::uint32_t m_LimitMs;
        const char* m_GateActor;
        const char* m_FinishActor;
        float m_GateLift;      /* zoveel hoger dan m_Pos staat de poort */
        int m_Hearts;          /* voor iedereen gelijk, in kwarten */
        float m_Stamina;       /* idem ; 1000 is een wiel */
        Edge m_Edge = {};
        const Own* m_Own = nullptr;
    };

    constexpr std::uint32_t NoTime = 0;

    /* Welke poorten staan er : in de lucht de hele baan, ook wat al gehaald is (na een val staan ze er dan meteen weer), anders de vorige en
       de volgende drie. */
    constexpr int GateSlots = 12;
    struct GateRange { int m_First = 0, m_End = 0; };
    inline GateRange GatesShown(const Course& c, int next) {
        if (c.m_Way == Way::Fly && c.m_Count <= GateSlots)
            return { 0, c.m_Count };
        const int end = next + 3 < c.m_Count ? next + 3 : c.m_Count;
        return { next > 0 ? next - 1 : 0, end };
    }
    /* De k-de om aan te vragen : eerst de volgende en wat erna komt, dan pas wat al gehaald is. */
    inline int GateOrder(const GateRange& r, int next, int k) {
        const int n = r.m_End - r.m_First, from = next < r.m_End ? next - r.m_First : 0;
        return r.m_First + (from + k) % n;
    }

    inline float Flat(const float a[3], const float b[3]) { return std::hypot(b[0] - a[0], b[2] - a[2]); }
    inline float Far(const float a[3], const float b[3]) { return std::sqrt((b[0] - a[0]) * (b[0] - a[0]) + (b[1] - a[1]) * (b[1] - a[1]) + (b[2] - a[2]) * (b[2] - a[2])); }

    /* Vorige punt van de baan : de start, of een poort. */
    inline const float* Before(const Course& c, int gate) { return gate <= 0 ? c.m_Start : c.m_Gates[gate - 1].m_Pos; }

    /* Kijkrichting (rad) van een poort : tussen de weg erheen en de weg erna in. gate -1 : de start. */
    inline float YawAt(const Course& c, int gate) {
        if (gate < 0)
            return c.m_Yaw;
        const float* a = Before(c, gate);
        const float* b = c.m_Gates[gate].m_Pos;
        const float* d = gate + 1 < c.m_Count ? c.m_Gates[gate + 1].m_Pos : b;
        float x = 0.0f, z = 0.0f;
        if (const float n = Flat(a, b); n > 0.01f)
            x += (b[0] - a[0]) / n, z += (b[2] - a[2]) / n;
        if (const float n = Flat(b, d); n > 0.01f)
            x += (d[0] - b[0]) / n, z += (d[2] - b[2]) / n;
        return std::fabs(x) + std::fabs(z) < 0.01f ? c.m_Yaw : std::atan2(x, z);
    }

    /* Matrix 3x4 zoals het spel hem heeft, gedraaid om de hoogte-as. */
    inline void MatrixAt(const float pos[3], float yaw, float out[12]) {
        const float s = std::sin(yaw), c = std::cos(yaw);
        const float m[12] = { c, 0.0f, s, pos[0], 0.0f, 1.0f, 0.0f, pos[1], -s, 0.0f, c, pos[2] };
        std::memcpy(out, m, sizeof(m));
    }

    inline bool WayOk(Way way, std::uint8_t state) {
        const bool glide = state == anim_state::Glide;
        if (way == Way::Fly)
            return glide || state == anim_state::Fall;
        return !glide && state != anim_state::Horse && state != anim_state::Bike;
    }

    enum class Event : std::uint8_t { None, Passed, Finish, WrongWay, Missed, Fallen, Outside, Water, Landed, Glided };
    /* Hierna moet Link terug naar de laatste poort. */
    inline bool Back(Event e) { return e >= Event::Missed; }

    class Runner {
    public:
        void Begin(const Course& c) { *this = {}; m_Course = &c; }

        int Next() const { return m_Next; }              /* volgende poort, ook : aantal gehaalde */
        float PassedPart() const { return m_Part; }      /* waar tussen het vorige en dit beeld de poort lag (0..1) */
        /* Net langs een poort zonder dat hij telde : hoever opzij en hoeveel hoger dan het midden. Voor het logboek. */
        struct Skip { bool m_On = false; float m_Side = 0.0f, m_Up = 0.0f; };
        const Skip& Skipped() const { return m_Skip; }
        /* Link is net neergezet : de sprong erheen telt niet als door een poort gaan. */
        void Placed() { m_Has = false; m_BadMs = 0; }

        Event Step(const float pos[3], std::uint8_t state, std::uint64_t now) {
            if (m_Course == nullptr || m_Next >= m_Course->m_Count)
                return Event::None;
            const Course& c = *m_Course;
            const Gate& g = c.m_Gates[m_Next];
            Event e = Event::None;
            m_Skip = {};
            float from[3];
            std::memcpy(from, pos, sizeof(from));
            if (m_Has && Far(m_Prev, pos) < JumpM)
                e = Cross(c, g, pos, state, from);
            const bool swims = state == anim_state::Swim || state == anim_state::SwimWait || state == anim_state::SwimDash;
            if (e == Event::None || e == Event::WrongWay) {
                const float* a = Before(c, m_Next);
                const float low = a[1] < g.m_Pos[1] ? a[1] : g.m_Pos[1], past = c.m_Way == Way::Climb ? 0.0f : Along(c, g, pos);
                Event bad = Event::None;
                if (swims)
                    bad = Event::Water;
                else if (pos[1] < low - c.m_Drop)
                    bad = Event::Fallen;
                else if (Beside(a, g.m_Pos, pos) > c.m_Off)
                    bad = Event::Outside;
                else if (past > (c.m_Way == Way::Fly ? MissedFlyM : MissedM))
                    bad = Event::Missed;
                /* Bij de start mag hij nog op de rand staan ; daarna is de grond (of een wand) het einde van de vlucht. */
                else if (c.m_Way == Way::Fly && m_Next > 0 && !WayOk(c.m_Way, state) && !Rests(c.m_Gates[m_Next - 1], pos) && !Rests(g, pos))
                    bad = Event::Landed;
                else if (c.m_Way == Way::Climb && state == anim_state::Glide)
                    bad = Event::Glided;
                /* Voorbij de poort en dan te laag : zeg wat er echt mis is. */
                if (c.m_Way == Way::Fly && past > 0.0f && (bad == Event::Fallen || bad == Event::Outside))
                    bad = Event::Missed;
                /* Even wachten : een sprong over de rand kan nog goed komen. */
                if (bad == Event::None)
                    m_BadMs = 0;
                else if (m_BadMs == 0)
                    m_BadMs = now;
                else if (now - m_BadMs >= (bad == Event::Water ? 300u : bad == Event::Landed ? 1500u : 700u)) {
                    m_BadMs = 0;
                    e = bad;
                }
            }
            /* Na een poort verder vanaf die poort : ligt de volgende ook al achter hem (haperend beeld), dan telt die het beeld erna. */
            std::memcpy(m_Prev, from, sizeof(m_Prev));
            m_Has = true;
            return e;
        }

    private:
        static constexpr float MissedM = 30.0f, MissedFlyM = 45.0f, BelowM = 6.0f, AboveM = 25.0f;
        /* Zweven : de poort is in het echt een boog van 25 m breed die van 10 m onder tot 50 m boven dit midden te zien is. Tot 26-12-2026 telde
           een bol van 10 m, en wie 17 m boven het midden door de boog vloog moest terug. Nu alles in de gang, tot aan het dak (40 m). */
        static constexpr float FlyBelowM = 16.0f, FlyAboveM = 45.0f;
        /* Verder in een beeld : een teleport. Met 5 beelden per seconde legt een vallende Link er hooguit 10 af, en een hapering duurt weleens een seconde. */
        static constexpr float JumpM = 60.0f;

        static bool Rests(const Gate& g, const float p[3]) { return Flat(g.m_Pos, p) < g.m_Rest; }

        /* Hoe ver voorbij de poort, in zijn richting. */
        float Along(const Course& c, const Gate& g, const float p[3]) const {
            const float yaw = YawAt(c, m_Next);
            return (p[0] - g.m_Pos[0]) * std::sin(yaw) + (p[2] - g.m_Pos[2]) * std::cos(yaw);
        }

        static float Beside(const float a[3], const float b[3], const float p[3]) {
            const float x = b[0] - a[0], z = b[2] - a[2], n = x * x + z * z;
            float t = n < 0.01f ? 0.0f : ((p[0] - a[0]) * x + (p[2] - a[2]) * z) / n;
            t = t < 0.0f ? 0.0f : t > 1.0f ? 1.0f : t;
            /* Voorbij de poort heet "gemist", niet "buiten de baan". */
            return std::hypot(p[0] - a[0] - t * x, p[2] - a[2] - t * z);
        }

        /* from : bij een gehaalde poort de plek in het vlak ervan. */
        Event Cross(const Course& c, const Gate& g, const float pos[3], std::uint8_t state, float (&from)[3]) {
            float at[3];
            if (c.m_Way == Way::Climb) {
                /* Klimmen gaat alle kanten op : er dichtbij komen is genoeg. */
                m_Part = 1.0f;
                std::memcpy(at, pos, sizeof(at));
            } else {
                const float s0 = Along(c, g, m_Prev), s1 = Along(c, g, pos);
                if (s0 >= 0.0f || s1 < 0.0f)
                    return Event::None;
                m_Part = -s0 / (s1 - s0);
                for (int i = 0; i < 3; i++)
                    at[i] = m_Prev[i] + (pos[i] - m_Prev[i]) * m_Part;
            }
            const float up = at[1] - g.m_Pos[1];
            /* Onze klimbaan : de hele richel telt, van net eronder tot een sprong erboven. De plek ligt 1 a 1,5 m boven de richel. */
            const bool ledge = c.m_Way == Way::Climb && c.m_Own != nullptr;
            const bool in = ledge ? Flat(g.m_Pos, at) <= g.m_Half && up > -2.5f && up < 4.0f
                : c.m_Way == Way::Slide ? Flat(g.m_Pos, at) <= g.m_Half && up > -BelowM && up < AboveM
                : c.m_Way == Way::Fly ? Flat(g.m_Pos, at) <= g.m_Half && up > -FlyBelowM && up < FlyAboveM : Far(g.m_Pos, at) <= g.m_Half;
            if (!in) {
                if (c.m_Way != Way::Climb)
                    m_Skip = { true, Flat(g.m_Pos, at), up };
                return Event::None;
            }
            /* Onze zweefbaan hangt in de lucht : wie door de poort gaat, vliegt. Ook als hij net zijn doek dichtklapt of een klap uitdeelt. */
            const bool air = c.m_Way == Way::Fly && c.m_Own != nullptr;
            if (!air && !WayOk(c.m_Way, state) && !Rests(g, at))
                return Event::WrongWay;
            m_Next++;
            m_BadMs = 0;
            std::memcpy(from, at, sizeof(from));
            return m_Next == c.m_Count ? Event::Finish : Event::Passed;
        }

        const Course* m_Course = nullptr;
        int m_Next = 0;
        float m_Part = 0.0f;
        float m_Prev[3] = {};
        Skip m_Skip;
        bool m_Has = false;
        std::uint64_t m_BadMs = 0;
    };

    /*
     * Samen spelen : ieder stuurt steeds opnieuw hoe het met hem staat, dus een verloren regel of een kapotte verbinding geeft niets.
     *   MGAME <spel> <partij> <ronde> <leider> <fase> <poorten> <ms>
     * partij : nummer dat wie begon verzint ; ronde : 1, en een meer bij elke "nog eens". Van de server komt er een spelernummer voor.
     */
    enum class Phase : int { None, Invite, Coming, Ready, Go, Playing, Done, Gone, No, Count };

    struct Status {
        char m_Game[24] = {};
        std::uint32_t m_Run = 0;
        int m_Round = 0;
        bool m_Leader = false;
        Phase m_Phase = Phase::None;
        int m_Gate = 0;
        std::uint32_t m_Ms = 0;
    };

    inline int Write(const Status& s, char* out, int cap) {
        const int n = std::snprintf(out, static_cast<std::size_t>(cap), "MGAME %s %u %d %d %d %d %u\n", s.m_Game, static_cast<unsigned>(s.m_Run), s.m_Round,
            s.m_Leader ? 1 : 0, static_cast<int>(s.m_Phase), s.m_Gate, static_cast<unsigned>(s.m_Ms));
        return n > 0 && n < cap ? n : 0;
    }

    inline bool Read(const char* line, int& from, Status& s) {
        unsigned run = 0, ms = 0;
        int leader = 0, phase = 0, end = 0;
        s = {};
        if (std::sscanf(line, "MGAME %d %23s %u %d %d %d %d %u %n", &from, s.m_Game, &run, &s.m_Round, &leader, &phase, &s.m_Gate, &ms, &end) != 8 || line[end] != '\0')
            return false;
        s.m_Run = run;
        s.m_Ms = ms;
        s.m_Leader = leader == 1;
        s.m_Phase = static_cast<Phase>(phase);
        return from > 0 && run != 0 && s.m_Round >= 1 && s.m_Round <= 1000 && phase > 0 && phase < static_cast<int>(Phase::Count) && s.m_Gate >= 0 && s.m_Gate <= 200;
    }

    /* Beste uitslagen, bijgehouden door de server (tools/relay.py, MinigameTimes). */
    struct Best { int m_OwnGates = 0, m_Gates = 0; std::uint32_t m_OwnMs = 0, m_Ms = 0; char m_Name[32] = {}; };

    /* Bijnaam in hex naar tekst ; past hij niet, dan hele tekens van UTF-8. */
    inline bool Unhex(const char* hex, char* out, std::size_t cap) {
        const auto digit = [](char c) { return c >= '0' && c <= '9' ? c - '0' : c >= 'a' && c <= 'f' ? c - 'a' + 10 : -1; };
        std::size_t n = 0;
        for (; hex[0] != '\0'; hex += 2) {
            const int hi = digit(hex[0]), lo = hi < 0 ? -1 : digit(hex[1]);
            if (lo < 0)
                return false;
            const auto c = static_cast<unsigned char>(hi * 16 + lo);
            if (n + 1 >= cap) {
                if ((c & 0xc0) == 0x80) {
                    while (n > 0 && (static_cast<unsigned char>(out[n - 1]) & 0xc0) == 0x80)
                        n--;
                    n -= n > 0;
                }
                break;
            }
            out[n++] = static_cast<char>(c);
        }
        out[n] = '\0';
        return n > 0;
    }

    inline bool ReadBest(const char* line, char (&game)[24], Best& b) {
        char hex[196];
        int end = 0;
        b = {};
        return std::sscanf(line, "MBEST %23s %d %u %d %u %195s %n", game, &b.m_OwnGates, &b.m_OwnMs, &b.m_Gates, &b.m_Ms, hex, &end) == 6 && line[end] == '\0'
            && b.m_Gates > 0 && b.m_Ms > 0 && Unhex(hex, b.m_Name, sizeof(b.m_Name));
    }

    constexpr int MaxOthers = 3;
    constexpr std::uint64_t SilentMs = 12000;

    /* De anderen in deze partij. */
    class Party {
    public:
        struct Other { int m_Id = 0; Status m_Last; std::uint64_t m_SeenMs = 0; };

        void Clear() { *this = {}; }

        void Hear(int id, const Status& s, std::uint64_t now) {
            Other* free = nullptr;
            for (Other& o : m_Other) {
                if (o.m_Id == id) {
                    o.m_Last = s;
                    o.m_SeenMs = now;
                    return;
                }
                if (free == nullptr && (o.m_Id == 0 || !Here(o, now)))
                    free = &o;
            }
            if (free != nullptr && s.m_Phase != Phase::Gone && s.m_Phase != Phase::No)
                *free = { id, s, now };
        }

        static bool Here(const Other& o, std::uint64_t now) {
            return o.m_Id != 0 && o.m_Last.m_Phase != Phase::Gone && o.m_Last.m_Phase != Phase::No && now - o.m_SeenMs < SilentMs;
        }

        const Other& At(int i) const { return m_Other[i]; }

        int Count(std::uint64_t now) const {
            int n = 0;
            for (const Other& o : m_Other)
                n += Here(o, now);
            return n;
        }

        /* Ben ik degene die aftelt ? Wie begon, en is die weg, dan wie het laagste nummer heeft. */
        bool Lead(int own, bool started, std::uint64_t now) const {
            if (started)
                return true;
            for (const Other& o : m_Other)
                if (Here(o, now) && (o.m_Last.m_Leader || o.m_Id < own))
                    return false;
            return true;
        }

        /* Staat iedereen klaar voor deze ronde ? */
        bool AllReady(int round, std::uint64_t now) const {
            for (const Other& o : m_Other)
                if (Here(o, now) && (o.m_Last.m_Round < round || o.m_Last.m_Phase < Phase::Ready))
                    return false;
            return true;
        }

        /* De ander telt al af (of speelt) in deze ronde : wij ook. */
        bool Going(int round, std::uint64_t now) const {
            for (const Other& o : m_Other)
                if (Here(o, now) && o.m_Last.m_Round == round && (o.m_Last.m_Phase == Phase::Go || o.m_Last.m_Phase == Phase::Playing))
                    return true;
            return false;
        }

        int NewestRound(std::uint64_t now) const {
            int round = 0;
            for (const Other& o : m_Other)
                if (Here(o, now) && o.m_Last.m_Round > round)
                    round = o.m_Last.m_Round;
            return round;
        }

    private:
        Other m_Other[MaxOthers];
    };

    struct Line {
        int m_Id = 0;
        int m_Place = 0;
        std::uint32_t m_Ms = 0;
        int m_Gate = 0;
        bool m_Done = false, m_Gone = false;
    };

    /* Wie staat er voor : eerst wie binnen is op tijd, dan wie de meeste poorten heeft, wie stopte onderaan. */
    inline bool Ahead(const Line& a, const Line& b) {
        const auto rank = [](const Line& l) { return l.m_Done && l.m_Ms != NoTime ? 0 : l.m_Gone ? 2 : 1; };
        if (rank(a) != rank(b))
            return rank(a) < rank(b);
        if (rank(a) == 0)
            return a.m_Ms < b.m_Ms;
        return a.m_Gate > b.m_Gate;
    }

    /* Zet op volgorde en deelt de plaatsen uit ; gelijke tijd, gelijke plaats. */
    inline void Rank(Line* lines, int n) {
        for (int i = 1; i < n; i++)
            for (int k = i; k > 0 && Ahead(lines[k], lines[k - 1]); k--) {
                const Line t = lines[k];
                lines[k] = lines[k - 1];
                lines[k - 1] = t;
            }
        for (int i = 0; i < n; i++)
            lines[i].m_Place = !lines[i].m_Done || lines[i].m_Ms == NoTime ? 0 : i > 0 && lines[i].m_Ms == lines[i - 1].m_Ms ? lines[i - 1].m_Place : i + 1;
    }

    /* 1:02.34, zoals de klok van het spel. */
    inline void TimeText(std::uint32_t ms, char* out, std::size_t cap) {
        std::snprintf(out, cap, "%u:%02u.%02u", static_cast<unsigned>(ms / 60000), static_cast<unsigned>(ms / 1000 % 60), static_cast<unsigned>(ms / 10 % 100));
    }

}
