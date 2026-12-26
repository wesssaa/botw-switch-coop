/* Eigen banen (minigame_ramp_rules.hpp) : zig c++ -std=c++23 -O1 tools/test_minigame_ramp.cpp ; met een pad erachter leest hij ook een echte
   tracks.bin (test_build_tracks.py doet dat). */
#include "../plugin/overlay/source/program/minigame_courses.hpp"
#include "../plugin/overlay/source/program/minigame_ramp_rules.hpp"

#include <cstdio>
#include <vector>

using namespace coop::minigame_ramp_rules;

static int s_Fails = 0;
#define CHECK(x) do { if (!(x)) { std::printf("FOUT regel %d : %s\n", __LINE__, #x); s_Fails++; } } while (0)

static std::vector<std::uint8_t> s_File;
static Track s_Tracks[MaxTracks];
template <class T> static void Put(const T& v) {
    const auto* p = reinterpret_cast<const std::uint8_t*>(&v);
    s_File.insert(s_File.end(), p, p + sizeof(T));
}
static void PutText(const char* text, int length) {
    for (int i = 0, end = 0; i < length; i++) {
        end |= text[end ? 0 : i] == '\0';
        s_File.push_back(end ? 0 : static_cast<std::uint8_t>(text[i]));
    }
}
static int Load(long size) { return Read(s_File.data(), size, s_Tracks); }

/* Een rit : waar hij is na zoveel seconden, als meters langs de baan. */
struct Leg { float m_S, m_At; };
struct Result { int m_Most = 0, m_Waits = 0; bool m_Fell = false, m_Done = false; float m_Gap = 1e6f, m_Start = 0.0f; };
static float s_GateAt[32];
static int s_Gates = 0;
static void Spot(const Track& t, float along, float out[3]) {
    for (int i = 0; i + 1 < t.m_Points; i++) {
        const float n = Far(t.m_Point[i], t.m_Point[i + 1]);
        if (along <= n || i + 2 == t.m_Points) {
            for (int k = 0; k < 3; k++)
                out[k] = t.m_Point[i][k] + (t.m_Point[i + 1][k] - t.m_Point[i][k]) * (along < n ? along / n : 1.0f);
            return;
        }
        along -= n;
    }
}

/* Rijdt de baan af met 12 beelden per seconde. Het spel maakt de stukken een voor een, op volgorde van vragen (voorrangsrij), elk each s ; van
   dead tot dead + 45 s na de start maakt het niets. Terugzetten duurt 2 s, en zo lang rijdt hij door. */
static Result Ride(const Track& t, const std::vector<Leg>& ride, float each, float dead = 1e9f) {
    Result r;
    bool there[MaxPieces] = {}, asked[MaxPieces] = {}, want[MaxPieces] = {};
    std::vector<int> queue;
    const float end = Along(t, t.m_Point[t.m_Points - 1]) - 20.0f, frame = 1.0f / 12.0f;
    float at = 0.0f, busy = 0.0f, go = -1.0f, ridden = 0.0f, speed = 0.0f, put = -1.0f;
    int gate = -1;
    bool waits = false;
    for (int i = 0; i < t.m_Pieces; i++)
        there[i] = Wanted(t.m_Piece[i], t.m_Start, false, true);
    for (float now = 0.0f; now < 600.0f; now += frame) {
        float pos[3], back[3];
        Spot(t, at, pos);
        Spot(t, gate >= 0 ? s_GateAt[gate] : 0.0f, back);
        const auto stands = [&](int i) { return there[i]; };
        if (!queue.empty() && !(go >= 0.0f && now - go > dead && now - go < dead + 45.0f) && (busy += frame) >= each) {
            there[queue[0]] = true, asked[queue[0]] = false, busy = 0.0f;
            queue.erase(queue.begin());
        }
        Choose(t, pos, back, false, [&](int i) { return there[i] || asked[i]; }, want);
        int order[MaxPieces], stand = 0;
        Order(t, pos, order);
        for (int i = 0; i < t.m_Pieces; i++)
            if (!want[i]) {
                there[i] = asked[i] = false;
                std::erase(queue, i);
            }
        for (int k = 0; k < t.m_Pieces; k++)
            if (const int i = order[k]; want[i] && !there[i] && !asked[i] && MayAsk(static_cast<int>(queue.size())))
                asked[i] = true, queue.push_back(i);
        for (int i = 0; i < t.m_Pieces; i++)
            stand += there[i] || asked[i];
        r.m_Most = stand > r.m_Most ? stand : r.m_Most;
        if (go < 0.0f) {
            if (Complete(t, pos, stands, RaceOf(t)))
                r.m_Start = now, go = now + 3.8f;      /* 3-2-1 */
            continue;
        }
        if (now < go)
            continue;
        const float gap = Gap(t, pos, stands);
        if (!waits || now < put) {
            r.m_Gap = gap < r.m_Gap ? gap : r.m_Gap;
            r.m_Fell |= gap <= 0.0f;
        }
        if (!waits && MustWait(gap, speed))
            waits = true, put = now + 2.0f, r.m_Waits++;
        if (waits && now >= put) {
            at = gate >= 0 ? s_GateAt[gate] : 0.0f;
            Spot(t, at, pos);
            speed = 0.0f;
            if (MayGo(Gap(t, pos, stands)))
                waits = false;
            continue;
        }
        /* Verder met de snelheid die hij op deze plek had. */
        ridden += frame;
        float from = at;
        for (std::size_t k = 0; k + 1 < ride.size(); k++)
            if (at >= ride[k].m_At && at < ride[k + 1].m_At) {
                if (ridden < ride[k].m_S && k == 0)
                    break;                             /* staat nog bij de start */
                from = at + (ride[k + 1].m_At - ride[k].m_At) / (ride[k + 1].m_S - ride[k].m_S) * frame;
                break;
            }
        speed = (from - at) / frame;
        at = from;
        while (gate + 1 < s_Gates && at >= s_GateAt[gate + 1])
            gate++;
        if (at >= end) {
            r.m_Done = true;
            break;
        }
    }
    return r;
}

static void Tell(const char* what, float each, const Result& r) {
    std::printf("   %s, %.1f s per stuk : start na %.0f s, hooguit %d stukken, %d keer gewacht, kleinste stuk baan voor hem %.0f m%s\n", what,
        static_cast<double>(each), static_cast<double>(r.m_Start), r.m_Most, r.m_Waits, static_cast<double>(r.m_Gap), r.m_Done ? "" : ", NIET AANGEKOMEN");
}

/* Voorbij de finish : 27 m vlak (tracks.json : 38 m remvlak, de poort op 11 m), dan de wand. */
static void Stop() {
    for (const float speed : { 9.0f, 20.0f, 30.0f, 35.0f })
        for (const float fps : { 5.0f, 12.0f, 30.0f }) {
            float past = 0.0f;
            while (!MustStop(past, speed) && past < 100.0f)
                past += speed / fps;
            CHECK(past > StopM && past < 27.0f - 5.0f);
        }
    CHECK(!MustStop(20.0f, 5.0f) && !MustStop(5.0f, 30.0f));
}

/* De surfbaan : er staan er nooit meer dan LiveMost, hij rijdt nooit door een gat, en hij komt altijd aan. */
static void Surf(const Track& t) {
    const coop::minigame_rules::Course* found = nullptr;
    for (const auto& k : coop::minigame_courses::All)
        found = std::strcmp(k.m_Id, "surfbaan3") == 0 ? &k : found;
    CHECK(found != nullptr);
    if (found == nullptr)
        return;
    const auto& c = *found;
    s_Gates = c.m_Count;
    for (int i = 0; i < s_Gates; i++) {
        s_GateAt[i] = Along(t, c.m_Gates[i].m_Pos);
        CHECK(s_GateAt[i] - (i > 0 ? s_GateAt[i - 1] : 0.0f) < 200.0f);
    }
    const auto good = [&](const Result& r) { return r.m_Done && !r.m_Fell && r.m_Most <= LiveMost; };
    /* Precies de rit van 26-12-2026, 00:05:02 tot 00:06:36 : stond 48 s stil, en was toen op deze tijden bij poort 1 tot en met 10. */
    std::vector<Leg> log = { { 47.0f, 0.0f } };
    const float gates[] = { 52.57f, 55.98f, 62.83f, 66.72f, 71.13f, 77.59f, 81.81f, 85.21f, 88.95f, 94.20f };
    for (int i = 0; i < 10; i++)
        log.push_back({ gates[i], s_GateAt[i] });
    log.push_back({ 94.20f + (2000.0f - s_GateAt[9]) / 15.0f, 2000.0f });
    for (const float each : { 1.0f, 2.0f, 3.0f, 3.6f }) {
        const Result r = Ride(t, log, each);
        Tell("rit uit het log", each, r);
        CHECK(good(r) && r.m_Waits == 0);
    }
    /* En met wat er toen misging : 45 s lang komt er niets bij, vanaf 00:06:01,7. Dan wacht hij, en rijdt daarna door. */
    for (const float dead : { 0.0f, 30.0f, 59.3f, 70.0f }) {
        const Result r = Ride(t, log, 2.0f, dead);
        Tell("rit uit het log, 45 s geen nieuw stuk", 2.0f, r);
        CHECK(good(r));
    }
    for (const float speed : { 12.0f, 15.0f, 20.0f, 25.0f, 30.0f, 35.0f })
        for (const float each : { 1.2f, 2.0f, 2.5f, 3.0f, 3.6f }) {
            const std::vector<Leg> fast = { { 0.0f, 0.0f }, { 2000.0f / speed, 2000.0f } };
            const Result r = Ride(t, fast, each), stuck = Ride(t, fast, each, 200.0f / speed);
            char what[48];
            std::snprintf(what, sizeof(what), "%.0f m/s", static_cast<double>(speed));
            Tell(what, each, r);
            CHECK(good(r) && good(stuck) && stuck.m_Waits > 0);
            /* Gemeten : 1,2 tot 2 s per stuk. Dan hoeft hij tot 30 m/s nooit te wachten. */
            CHECK(speed > 30.0f || each > 2.0f || r.m_Waits == 0);
        }
}

int main(int argc, char** argv) {
    PutText("CTK1", 4);
    Put(std::uint32_t { 1 });
    PutText("baan1", IdLength);
    for (float f : { 0.0f, 100.0f, 0.0f, 0.0f, 0.0f, 60.0f, 0.0f, 12.5f })
        Put(f);
    Put(std::uint32_t { 2 });
    Put(std::uint32_t { 4 });
    for (int i = 0; i < 2; i++) {
        PutText(i == 0 ? "CoopTrack_baan1_00" : "CoopTrack_baan1_01", NameLength);
        for (float f : { 0.0f, 100.0f, 15.0f + 685.0f * static_cast<float>(i) })
            Put(f);
    }
    for (float f : { 0.0f, 100.0f, 0.0f, 0.0f, 98.0f, 10.0f, 5.0f, 96.0f, 20.0f, 15.0f, 90.0f, 20.0f })
        Put(f);
    const long size = static_cast<long>(s_File.size());
    CHECK(Load(size) == 1);
    CHECK(Load(size - 1) == 0);
    CHECK(Read(nullptr, 0, s_Tracks) == 0);
    s_File.push_back(0);
    CHECK(Load(size + 1) == 0);
    s_File[0] = 'X';
    CHECK(Load(size) == 0);
    s_File[0] = 'C';
    s_File[8 + IdLength + 32] = 200;                   /* te veel stukken */
    CHECK(Load(size) == 0);
    s_File[8 + IdLength + 32] = 2;
    CHECK(Load(size) == 1);

    const Track* t = Find(s_Tracks, 1, "baan1");
    CHECK(t != nullptr && Find(s_Tracks, 1, "baan2") == nullptr && Find(s_Tracks, 1, nullptr) == nullptr);
    if (t != nullptr) {
        const float start[3] = { 0.0f, 101.0f, 0.0f };
        CHECK(Wanted(t->m_Piece[0], start, false) && !Wanted(t->m_Piece[1], start, false) && Wanted(t->m_Piece[1], start, true));
        CHECK(Wanted(t->m_Piece[0], start, false, true) && Wanted(t->m_Piece[1], start, true, true));
        int order[MaxPieces];
        const float far[3] = { 0.0f, 100.0f, 690.0f }, away[3] = { 7000.0f, 100.0f, 0.0f };
        Order(*t, start, order);
        CHECK(order[0] == 0 && order[1] == 1);
        Order(*t, far, order);
        CHECK(order[0] == 1 && order[1] == 0);
        /* Klaar zodra het stuk bij hem staat ; ver weg nooit zonder het stuk bij de start. */
        CHECK(Complete(*t, start, [](int i) { return i == 0; }) && !Complete(*t, start, [](int i) { return i == 1; }));
        CHECK(!Complete(*t, away, [](int) { return false; }) && !Complete(*t, far, [](int i) { return i == 0; }));
        CHECK(Nearest(*t, start) == 0 && std::fabs(YawAt(*t, 0)) < 0.001f && YawAt(*t, 2) > 0.5f);
        /* Gat voor hem : stuk 1 ligt op 685 m, maar de middenlijn is kort ; ligt er niets onder hem, dan 0. */
        CHECK(Gap(*t, start, [](int) { return true; }) > 1e5f && Gap(*t, start, [](int) { return false; }) == 0.0f);
        CHECK(MustWait(44.0f, 0.0f) && !MustWait(46.0f, 0.0f) && MustWait(100.0f, 30.0f) && !MustWait(106.0f, 60.0f) && MayGo(GoM) && !MayGo(GoM - 1.0f));
        const float low[3] = { 0.0f, 100.0f - LostM - 1.0f, 0.0f }, side[3] = { 8.0f, 106.0f, 0.0f };
        CHECK(Fallen(*t, low) && !Fallen(*t, side) && !Fallen(*t, start));
    }
    if (argc > 1) {
        std::FILE* f = std::fopen(argv[1], "rb");
        CHECK(f != nullptr);
        s_File.assign(1 << 20, 0);
        const long n = f != nullptr ? static_cast<long>(std::fread(s_File.data(), 1, s_File.size(), f)) : 0;
        const int count = Load(n);
        CHECK(count > 0 && n <= 24576);                /* zo groot is de buffer in config.cpp */
        for (int i = 0; i < count; i++) {
            const Track& a = s_Tracks[i];
            CHECK(Far(a.m_Start, a.m_Ground) <= 200.0f && Far(a.m_Start, a.m_Point[0]) < 0.01f && !Fallen(a, a.m_Start));
            bool want[MaxPieces] = {};
            int near = 0;
            Choose(a, a.m_Start, a.m_Start, false, [](int) { return false; }, want);
            for (int k = 0; k < a.m_Pieces; k++)
                near += want[k];
            CHECK(a.m_Pieces < LongPieces || near == LiveMost);
            int first = 0;
            for (int k = 0; k < a.m_Pieces; k++)
                first += Wanted(a.m_Piece[k], a.m_Start, false, true);
            CHECK(near > 0 && first > 0 && first <= near);
            if (std::strcmp(a.m_Id, "surfbaan") == 0)
                Surf(a), Stop();
            std::printf("   eerst %d, ", first);
            std::printf("%s : %d stukken (%d bij de start), %d punten\n", a.m_Id, a.m_Pieces, near, a.m_Points);
        }
    }
    std::printf(s_Fails == 0 ? "alles goed\n" : "%d fouten\n", s_Fails);
    return s_Fails != 0;
}
