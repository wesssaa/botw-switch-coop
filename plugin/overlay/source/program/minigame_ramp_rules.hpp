#pragma once

#include <cmath>
#include <cstdint>
#include <cstring>

/* Eigen banen (minigame_ramp.hpp) zonder spel te testen : tools/test_minigame_ramp.cpp. Het bestand komt van tools/build_tracks.py. */
namespace coop::minigame_ramp_rules {

    constexpr int MaxTracks = 8, MaxPieces = 48, MaxPoints = 64, IdLength = 16, NameLength = 40;
    constexpr float NearM = 650.0f, FarM = 750.0f;     /* stukken binnen NearM komen erbij, voorbij FarM gaan ze weg : zo ziet hij de hele baan */
    constexpr float ReadyM = 150.0f;                   /* staan de stukken zo dichtbij, dan mag Link erop ; de rest komt daarna */
    constexpr float RaceM = 350.0f;                    /* en zo ver moet hij er bij het aftellen staan */
    /* Een lange baan (de surfbaan : 1100 m) staat er niet in een keer. Er staan er hooguit LiveMost : het stuk van de laatste poort (daar komt hij
       na een val terug) en alles daarna, op volgorde. Wat achter die poort ligt gaat meteen weg. */
    constexpr int LongPieces = 16, LiveMost = 11;
    constexpr float BackM = 45.0f;                     /* zover achter de poort blijft een stuk nog staan (halve lengte : 28 m) */
    constexpr float ClimbM = 40.0f;                    /* gaat hij zover terug voorbij de poort, dan telt waar hij is */
    constexpr float LongRaceM = 450.0f;                /* daar gaat hij harder : ligt er meer klaar bij het aftellen */
    /* Drie tegelijk in de voorrangsrij van het spel (game::RequestCreateActor, first) : hij maakt ze op volgorde, 1 tot 3 s per stuk. */
    constexpr int AskAtOnce = 3;
    inline bool MayAsk(int waiting) { return waiting < AskAtOnce; }
    /* Een gat voor hem : ruim ervoor terug naar de laatste poort, en pas weer verder als er genoeg ligt. */
    constexpr float HalfM = 28.0f, GapM = 45.0f, GapS = 2.0f, GoM = 200.0f;
    inline bool MustWait(float gap, float speed) { return gap < GapM + GapS * (speed < 30.0f ? speed : 30.0f); }
    inline bool MayGo(float gap) { return gap >= GoM; }
    /* Voorbij de finish : 27 m vlak en dan een steile wand. Gaat hij zover na de poort nog zo hard, dan zet de mod hem stil. */
    constexpr float StopM = 14.0f, StopSpeed = 8.0f;
    inline bool MustStop(float past, float speed) { return past > StopM && speed > StopSpeed; }
    constexpr float LostM = 12.0f;                     /* zover onder het laagste punt : van de baan gevallen */

    struct Piece {
        char m_Actor[NameLength];
        float m_Pos[3];
    };
    struct Track {
        char m_Id[IdLength] = {};
        float m_Start[3] = {};                         /* midden van de bodem */
        float m_Yaw = 0.0f;                            /* rad, 0 : +Z */
        float m_Ground[3] = {};                        /* gewone grond in de buurt, om uit een laadscherm te komen */
        float m_Half = 0.0f;                           /* halve breedte */
        int m_Pieces = 0, m_Points = 0;
        Piece m_Piece[MaxPieces] = {};
        float m_Point[MaxPoints][3] = {};              /* middenlijn, ongeveer elke 10 m */
    };

    inline float Far(const float a[3], const float b[3]) {
        return std::sqrt((b[0] - a[0]) * (b[0] - a[0]) + (b[1] - a[1]) * (b[1] - a[1]) + (b[2] - a[2]) * (b[2] - a[2]));
    }

    /* Aantal banen, of 0 als het bestand niet klopt : dan liever geen baan dan een halve. */
    inline int Read(const std::uint8_t* data, long size, Track (&out)[MaxTracks]) {
        long at = 0;
        const auto take = [&](void* to, long n) {
            if (n > size - at)
                return false;
            std::memcpy(to, data + at, static_cast<std::size_t>(n));
            at += n;
            return true;
        };
        char magic[4];
        std::uint32_t count = 0;
        if (data == nullptr || !take(magic, 4) || std::memcmp(magic, "CTK1", 4) != 0 || !take(&count, 4) || count > MaxTracks)
            return 0;
        for (std::uint32_t i = 0; i < count; i++) {
            Track& t = out[i];
            t = {};
            std::uint32_t pieces = 0, points = 0;
            if (!take(t.m_Id, IdLength) || !take(t.m_Start, 12) || !take(&t.m_Yaw, 4) || !take(t.m_Ground, 12) || !take(&t.m_Half, 4) || !take(&pieces, 4)
                || !take(&points, 4) || pieces == 0 || pieces > MaxPieces || points < 2 || points > MaxPoints || t.m_Id[IdLength - 1] != '\0')
                return 0;
            t.m_Pieces = static_cast<int>(pieces);
            t.m_Points = static_cast<int>(points);
            for (int k = 0; k < t.m_Pieces; k++)
                if (!take(t.m_Piece[k].m_Actor, NameLength) || !take(t.m_Piece[k].m_Pos, 12) || t.m_Piece[k].m_Actor[NameLength - 1] != '\0'
                    || std::strncmp(t.m_Piece[k].m_Actor, "CoopTrack_", 10) != 0)
                    return 0;
            if (!take(t.m_Point, 12l * t.m_Points))
                return 0;
        }
        return at == size ? static_cast<int>(count) : 0;
    }

    inline const Track* Find(const Track (&all)[MaxTracks], int count, const char* id) {
        for (int i = 0; id != nullptr && i < count; i++)
            if (std::strcmp(all[i].m_Id, id) == 0)
                return &all[i];
        return nullptr;
    }

    /* Punt van de middenlijn dat het dichtst bij is. */
    inline int Nearest(const Track& t, const float pos[3]) {
        int best = 0;
        for (int i = 1; i < t.m_Points; i++)
            if (Far(t.m_Point[i], pos) < Far(t.m_Point[best], pos))
                best = i;
        return best;
    }

    /* Moet dit stuk er staan ? Met speling, dan knippert het niet op de grens. */
    /* first : alleen het begin, zolang het spel nog laadt. Zijn laadscherm wacht op elk stuk dat wij vragen. */
    inline bool Wanted(const Piece& piece, const float player[3], bool there, bool first = false) {
        return Far(piece.m_Pos, player) < (there ? FarM : first ? ReadyM : NearM);
    }
    /* Hoever langs de middenlijn (m). */
    inline float Along(const Track& t, const float pos[3]) {
        float best = 1e12f, along = 0.0f, done = 0.0f;
        for (int i = 0; i + 1 < t.m_Points; i++) {
            const float* a = t.m_Point[i];
            const float* b = t.m_Point[i + 1];
            const float d[3] = { b[0] - a[0], b[1] - a[1], b[2] - a[2] }, n = d[0] * d[0] + d[1] * d[1] + d[2] * d[2];
            float k = n > 0.0f ? ((pos[0] - a[0]) * d[0] + (pos[1] - a[1]) * d[1] + (pos[2] - a[2]) * d[2]) / n : 0.0f;
            k = k < 0.0f ? 0.0f : k > 1.0f ? 1.0f : k;
            const float at[3] = { a[0] + d[0] * k, a[1] + d[1] * k, a[2] + d[2] * k }, far = Far(at, pos), length = std::sqrt(n);
            if (far < best)
                best = far, along = done + length * k;
            done += length;
        }
        return along;
    }

    /* Welke stukken horen er nu te staan ? back : daar komt hij na een val terug. there(i) : staat er al, of is gevraagd. */
    template <class There> void Choose(const Track& t, const float player[3], const float back[3], bool first, There there, bool (&want)[MaxPieces]) {
        if (first || t.m_Pieces < LongPieces) {
            for (int i = 0; i < t.m_Pieces; i++)
                want[i] = Wanted(t.m_Piece[i], player, there(i), first);
            return;
        }
        const float me = Along(t, player), gate = Along(t, back), from = (me < gate - ClimbM ? me : gate) - BackM;
        float at[MaxPieces];
        for (int i = 0; i < t.m_Pieces; i++)
            at[i] = Along(t, t.m_Piece[i].m_Pos);
        for (int i = 0; i < t.m_Pieces; i++) {
            int before = 0;
            for (int k = 0; k < t.m_Pieces; k++)
                before += at[k] >= from && (at[k] < at[i] || (at[k] == at[i] && k < i));
            want[i] = at[i] >= from && before < LiveMost;
        }
    }

    /* Zoveel meter baan ligt er nog voor hem tot het eerste gat, 0 : er is niets onder hem. */
    template <class There> float Gap(const Track& t, const float pos[3], There there) {
        const float me = Along(t, pos);
        float gap = 1e6f;
        for (int i = 0; i < t.m_Pieces; i++) {
            const float to = there(i) ? 1e6f : Along(t, t.m_Piece[i].m_Pos) - me;
            if (to > -HalfM && to - HalfM < gap)
                gap = to > HalfM ? to - HalfM : 0.0f;
        }
        return gap;
    }

    inline float RaceOf(const Track& t) { return t.m_Pieces < LongPieces ? RaceM : LongRaceM; }

    /* Volgorde om aan te vragen : het dichtste stuk eerst. */
    inline void Order(const Track& t, const float player[3], int (&out)[MaxPieces]) {
        for (int i = 0; i < t.m_Pieces; i++) {
            int k = i;
            for (; k > 0 && Far(t.m_Piece[out[k - 1]].m_Pos, player) > Far(t.m_Piece[i].m_Pos, player); k--)
                out[k] = out[k - 1];
            out[k] = i;
        }
    }

    /* Mag Link erop ? Het stuk bij de start staat er echt, en alles om hem heen. Is hij ergens anders, dan nooit. */
    template <class There> bool Complete(const Track& t, const float player[3], There there, float within = ReadyM) {
        int first = 0;
        for (int i = 0; i < t.m_Pieces; i++) {
            if (Far(t.m_Piece[i].m_Pos, player) < within && !there(i))
                return false;
            if (Far(t.m_Piece[i].m_Pos, t.m_Start) < Far(t.m_Piece[first].m_Pos, t.m_Start))
                first = i;
        }
        return t.m_Pieces > 0 && there(first);
    }

    /* Kijkrichting langs de baan bij punt i. */
    inline float YawAt(const Track& t, int i) {
        if (i <= 0)
            return t.m_Yaw;
        const int next = i + 1 < t.m_Points ? i + 1 : i;
        return std::atan2(t.m_Point[next][0] - t.m_Point[i - 1][0], t.m_Point[next][2] - t.m_Point[i - 1][2]);
    }
    /* Onder de baan : gemeten vanaf het punt waar hij het dichtst bij is. */
    inline bool Fallen(const Track& t, const float pos[3]) { return pos[1] < t.m_Point[Nearest(t, pos)][1] - LostM; }

}
