#pragma once

/*
 * Knopplaatjes die we zelf tekenen (geen enkel plaatje komt uit het spel) : een rond knopje, een schouderknop, een toets of een muis,
 * met de letter of het teken eruit gespaard, net als de witte plaatjes van het spel. Alleen rekenen, geen spelcode : tools/test_icon_draw.cpp.
 *
 * Maten : 1 is de straal van een ronde knop, (0, 0) het midden, y naar beneden.
 */
#include <cstdint>
#include <initializer_list>

namespace coop::icon_draw {

    enum class Frame : std::uint8_t { None, Round, Shoulder, Key, Mouse };

    struct Icon {
        Frame m_Frame = Frame::None;
        char m_Text[8] = {};   /* een tot vijf tekens, of een teken met een naam : "@enter" */

        constexpr bool operator==(const Icon&) const = default;
    };

    constexpr float Abs(float v) { return v < 0.0f ? -v : v; }
    constexpr float Min(float a, float b) { return a < b ? a : b; }
    constexpr float Max(float a, float b) { return a > b ? a : b; }
    constexpr float Clamp01(float v) { return Min(Max(v, 0.0f), 1.0f); }
    constexpr float Root(float v) { return v <= 0.0f ? 0.0f : __builtin_sqrtf(v); }

    constexpr bool Same(const char* a, const char* b) {
        for (; *a != '\0' && *a == *b; a++, b++) {}
        return *a == *b;
    }

    constexpr int Length(const char* text) {
        int n = 0;
        while (text[n] != '\0')
            n++;
        return n;
    }

    /* Letters : lijnen door punten "xy", een spatie tilt de pen op. x 0..6, y 0..8. */
    constexpr const char* Letter(char c) {
        switch (c) {
            case 'A': return "083068 1656";
            case 'B': return "0800405162534404 446567580 5808";
            case 'C': return "6250201102061728585 5866";
            case 'D': return "0008385765634000 3040";
            case 'E': return "60000868 0454";
            case 'F': return "600008 0454";
            case 'G': return "62502011020617285866643 6434";
            case 'H': return "0008 6068 0464";
            case 'I': return "3038 1050 1858";
            case 'J': return "505638281706";
            case 'K': return "0008 6005 2368";
            case 'L': return "000868";
            case 'M': return "0800356068";
            case 'N': return "08006860";
            case 'O': return "2040516266574828170602112 1120";
            case 'P': return "0800405162534505";
            case 'Q': return "2040516266574828170602112 1120 4668";
            case 'R': return "0800405162534404 3468";
            case 'S': return "61502010010314546567581807";
            case 'T': return "0060 3038";
            case 'U': return "000617285766 6660 2848 4857";
            case 'V': return "003860";
            case 'W': return "0018325860";
            case 'X': return "0068 6008";
            case 'Y': return "003460 3438";
            case 'Z': return "00600868";
            case '0': return "2040516266574828170602112 1120 4335";
            case '1': return "123038 1858";
            case '2': return "0211204051620868 5162";
            case '3': return "0110506163542 5424 5465675818 1807";
            case '4': return "48400666";
            case '5': return "60000343556657380 3818 1807";
            case '6': return "5030120206172848576655443415 1506";
            case '7': return "006028";
            case '8': return "2040516253443424130211 1120 2415060717284857666555 5544";
            case '9': return "6454243402112040516265563818 2413 1302";
            case '-': return "1454";
            case '=': return "1353 1555";
            case '+': return "0464 3137";
            case ',': return "3628";
            case '.': return "3738";
            case '/': return "6008";
            case '\\': return "0068";
            case ';': return "3233 3628";
            case '\'': return "3032";
            case '[': return "50202858";
            case ']': return "10404818";
            case '`': return "2042";
            case '*': return "3137 1155 1551";
            default: return nullptr;
        }
    }

    /* Tekens met een naam : vierkant raster, x 0..8, y 0..8. */
    constexpr const char* Symbol(const char* name) {
        struct Entry {
            const char *m_Name, *m_Lines;
        };
        static constexpr Entry all[] = {
            { "@up", "4840 134073" },
            { "@down", "4048 154875" },
            { "@left", "8404 310437" },
            { "@right", "0484 518457" },
            { "@arrows", "4048 0484 314051 374857 130415 738475" },
            { "@shift", "4084646828240440" },
            { "@caps", "4083636525230340 2868" },
            { "@space", "03068683" },
            { "@enter", "818505 320538" },
            { "@back", "3080883804 0430 4375 7345" },
            { "@tab", "0464 426446 8187" },
            { "@menu", "0181 0484 0787" },
            { "@view", "0050550500 3738888373" },
            { "@share", "4043 1133 7153 06088886" },
            { "@cross", "0088 8008" },
            { "@circle", "3050718385775838170503113 1130" },
            { "@square", "0080880800" },
            { "@tri", "40870740" },
        };
        for (const auto& entry : all)
            if (Same(entry.m_Name, name))
                return entry.m_Lines;
        return nullptr;
    }

    /* Elke lijn van een letter of teken : each(ax, ay, bx, by), een los punt heeft twee keer dezelfde plek. Linksboven op (x0, y0), een stap
       van het raster is (sx, sy). Een los cijfer aan het eind telt niet. */
    template <typename Each>
    constexpr void ForLines(const char* lines, float x0, float y0, float sx, float sy, Each&& each) {
        float ax = 0.0f, ay = 0.0f;
        bool pen = false;
        while (*lines != '\0') {
            if (*lines == ' ' || lines[1] == ' ' || lines[1] == '\0') {
                pen = false;
                lines++;
                continue;
            }
            const float bx = x0 + static_cast<float>(lines[0] - '0') * sx, by = y0 + static_cast<float>(lines[1] - '0') * sy;
            if (pen)
                each(ax, ay, bx, by);
            else if (lines[2] == '\0' || lines[2] == ' ' || lines[3] == ' ' || lines[3] == '\0')
                each(bx, by, bx, by);
            ax = bx;
            ay = by;
            pen = true;
            lines += 2;
        }
    }

    /* Elke lijn van een tekst om (0, 0) : each(ax, ay, bx, by, halve dikte). `room` : halve breedte die er is. Maten gemeten aan de letters
       van het spel zelf (Nt_KeyTexA_00, 27-12-2026) : een letter zo hoog als de halve knop, lijnen van een tiende. */
    template <typename Each>
    constexpr void ForText(const char* text, float room, float scale, Each&& each) {
        if (text[0] == '@') {
            const float half = 0.47f * scale;
            if (const char* lines = Symbol(text); lines != nullptr)
                ForLines(lines, -half, -half, half / 4.0f, half / 4.0f, [&](float ax, float ay, float bx, float by) { each(ax, ay, bx, by, 0.078f * scale); });
            return;
        }
        const int n = Length(text);
        if (n <= 0)
            return;
        static constexpr float heights[] = { 1.0f, 0.90f, 0.78f, 0.68f, 0.62f }, pens[] = { 0.095f, 0.085f, 0.066f, 0.056f, 0.050f };
        const int size = n > 5 ? 4 : n - 1;
        const float height = heights[size] * scale, pen = pens[size] * scale, gap = 0.11f * scale;
        const float fit = (2.0f * room - gap * static_cast<float>(n - 1)) / static_cast<float>(n);
        const float width = Min(height * 0.74f, fit);
        const float total = width * static_cast<float>(n) + gap * static_cast<float>(n - 1);
        for (int i = 0; i < n; i++)
            if (const char* lines = Letter(text[i]); lines != nullptr)
                ForLines(lines, -total / 2.0f + static_cast<float>(i) * (width + gap) + pen, -height / 2.0f + pen, (width - 2.0f * pen) / 6.0f,
                    (height - 2.0f * pen) / 8.0f, [&](float ax, float ay, float bx, float by) { each(ax, ay, bx, by, pen); });
    }

    /* ---- Vormen over elkaar ---- */

    struct Point {
        float m_X, m_Y;
    };

    /* Een schuine lijn met ronde einden, een rechthoek met ronde hoeken (dan is A het midden en B de halve maat), of een vloeiende omtrek
       (dan is A de plek van zijn (0, 0) en B de schaal ; een negatieve schaal spiegelt). */
    struct Shape {
        float m_Ax, m_Ay, m_Bx, m_By;
        float m_Round;                  /* halve dikte van de lijn, of de ronding van de hoek */
        float m_Left, m_Right, m_Top, m_Bottom;   /* hierbinnen */
        std::uint8_t m_Level;
        bool m_Box;
        std::int16_t m_First = 0, m_Last = 0;     /* rijen waar hij in staat, [first, last) ; SceneOf::Add rekent ze uit */
        std::int16_t m_Number = 0;                /* zoveel punten heeft de omtrek ; 0 : geen omtrek */
        const Point* m_Points = nullptr;
    };

    /* Een gesloten vloeiende lijn door N punten (Catmull-Rom), als veelhoek. Wordt bij het bouwen uitgerekend. */
    inline constexpr int Steps = 8;
    template <int N>
    struct Outline {
        Point m_Points[N * Steps];

        /* Dezelfde vorm, rondom zoveel groter. */
        constexpr Outline Grown(float by) const {
            Outline out {};
            constexpr int All = N * Steps;
            float area = 0.0f;
            for (int i = 0; i < All; i++) {
                const Point a = m_Points[i], b = m_Points[(i + 1) % All];
                area += a.m_X * b.m_Y - b.m_X * a.m_Y;
            }
            for (int i = 0; i < All; i++) {
                const Point a = m_Points[(i + All - 1) % All], b = m_Points[(i + 1) % All];
                const float dx = b.m_X - a.m_X, dy = b.m_Y - a.m_Y, square = dx * dx + dy * dy;
                float length = Max(square, 1e-3f);   /* wortel met de hand : dit wordt bij het bouwen uitgerekend */
                for (int k = 0; k < 24; k++)
                    length = 0.5f * (length + square / length);
                const float step = (area > 0.0f ? by : -by) / length;
                out.m_Points[i] = { m_Points[i].m_X + dy * step, m_Points[i].m_Y - dx * step };
            }
            return out;
        }
    };
    template <int N>
    constexpr Outline<N> Smooth(const Point (&points)[N]) {
        Outline<N> out {};
        for (int i = 0; i < N; i++) {
            const Point a = points[(i + N - 1) % N], b = points[i], c = points[(i + 1) % N], d = points[(i + 2) % N];
            const auto at = [](float p, float q, float r, float s, float t) {
                return 0.5f * (2.0f * q + (r - p) * t + (2.0f * p - 5.0f * q + 4.0f * r - s) * t * t + (3.0f * q - p - 3.0f * r + s) * t * t * t);
            };
            for (int k = 0; k < Steps; k++) {
                const float t = static_cast<float>(k) / static_cast<float>(Steps);
                out.m_Points[i * Steps + k] = { at(a.m_X, b.m_X, c.m_X, d.m_X, t), at(a.m_Y, b.m_Y, c.m_Y, d.m_Y, t) };
            }
        }
        return out;
    }
    /* Alleen de rechterhelft geven, van boven naar onder ; het eerste en het laatste punt liggen op de middellijn. */
    template <int N>
    constexpr Outline<2 * N - 2> SmoothBoth(const Point (&half)[N]) {
        Point all[2 * N - 2] {};
        for (int i = 0; i < N; i++)
            all[i] = half[i];
        for (int i = 1; i < N - 1; i++)
            all[2 * N - 2 - i] = { -half[i].m_X, half[i].m_Y };
        return Smooth(all);
    }

    /* Een tekening : vormen in beeldpunten van het plaatje, y naar beneden. */
    template <int Capacity>
    struct SceneOf {
        Shape m_Shapes[Capacity];
        int m_Count = 0;
        bool m_Full = false;

        constexpr void Clear() {
            m_Count = 0;
            m_Full = false;
        }
        constexpr void Add(Shape shape) {
            if (m_Count == Capacity) {
                m_Full = true;
                return;
            }
            const float reach = shape.m_Box ? shape.m_By + 0.5f : shape.m_Round + 0.5f;
            const float top = Max((shape.m_Box ? shape.m_Ay : Min(shape.m_Ay, shape.m_By)) - reach, shape.m_Top);
            const float bottom = Min((shape.m_Box ? shape.m_Ay : Max(shape.m_Ay, shape.m_By)) + reach, shape.m_Bottom);
            shape.m_First = static_cast<std::int16_t>(Min(Max(top + 0.5f, 0.0f), 2000.0f));
            shape.m_Last = static_cast<std::int16_t>(Min(Max(bottom + 0.5f, 0.0f), 2000.0f));
            m_Shapes[m_Count++] = shape;
        }
        /* Rechte lijnen en punten zijn ook rechthoeken : daarvan is het binnenste zonder rekenen te vullen. */
        constexpr void Line(float ax, float ay, float bx, float by, float pen, int level) {
            if (ax == bx || ay == by)
                Box((ax + bx) / 2.0f, (ay + by) / 2.0f, Abs(bx - ax) / 2.0f + pen, Abs(by - ay) / 2.0f + pen, pen, level);
            else
                Add({ ax, ay, bx, by, pen, -1e6f, 1e6f, -1e6f, 1e6f, static_cast<std::uint8_t>(level), false });
        }
        constexpr void Box(float x, float y, float halfW, float halfH, float round, int level) {
            Piece(x, y, halfW, halfH, round, level, -1e6f, 1e6f, -1e6f, 1e6f);
        }
        /* Alleen het stuk tussen left, right, top en bottom. */
        constexpr void Piece(float x, float y, float halfW, float halfH, float round, int level, float left, float right, float top, float bottom) {
            Add({ x, y, halfW, halfH, Min(round, Min(halfW, halfH)), left, right, top, bottom, static_cast<std::uint8_t>(level), true });
        }
        /* Een omtrek met zijn (0, 0) op (x, y). De punten moeten blijven bestaan. */
        template <int N>
        constexpr void Fill(const Outline<N>& outline, float x, float y, float scaleX, float scaleY, int level) {
            float top = 1e6f, bottom = -1e6f;
            for (const Point& p : outline.m_Points) {
                top = Min(top, y + scaleY * p.m_Y);
                bottom = Max(bottom, y + scaleY * p.m_Y);
            }
            Shape shape { x, y, scaleX, scaleY, 0.0f, -1e6f, 1e6f, -1e6f, 1e6f, static_cast<std::uint8_t>(level), false };
            shape.m_First = static_cast<std::int16_t>(Min(Max(top, 0.0f), 2000.0f));
            shape.m_Last = static_cast<std::int16_t>(Min(Max(bottom + 1.0f, 0.0f), 2000.0f));
            shape.m_Points = outline.m_Points;
            shape.m_Number = static_cast<std::int16_t>(N * Steps);
            if (m_Count == Capacity)
                m_Full = true;
            else
                m_Shapes[m_Count++] = shape;
        }
        constexpr void Edged(float x, float y, float halfW, float halfH, float round, float edge, int border, int level) {
            Box(x, y, halfW + edge, halfH + edge, round + edge, border);
            Box(x, y, halfW, halfH, round, level);
        }
        constexpr void Disc(float x, float y, float radius, int level) { Box(x, y, radius, radius, radius, level); }
        /* size : straal van een ronde knop waar deze tekst in past ; room : halve breedte. */
        constexpr void Text(const char* text, float x, float y, float size, float room, int level) {
            ForText(text, room / size, 1.0f, [&](float ax, float ay, float bx, float by, float pen) {
                Line(x + ax * size, y + ay * size, x + bx * size, y + by * size, pen * size, level);
            });
        }
    };

    inline constexpr int WidestRow = 576;

    /* Rij y van een omtrek : elke zijde legt in zijn vakjes neer hoeveel er rechts van hem dicht is, daarna tellen we op van links naar rechts. */
    constexpr void InkOutline(const Shape& s, int y, int width, std::uint8_t* ink, int& from, int& to) {
        float cells[WidestRow + 2] = {};
        const float top = static_cast<float>(y), bottom = top + 1.0f, limit = static_cast<float>(width);
        int first = width, last = -1;
        Point a { s.m_Ax + s.m_Bx * s.m_Points[s.m_Number - 1].m_X, s.m_Ay + s.m_By * s.m_Points[s.m_Number - 1].m_Y };
        for (int i = 0; i < s.m_Number; i++) {
            const Point b { s.m_Ax + s.m_Bx * s.m_Points[i].m_X, s.m_Ay + s.m_By * s.m_Points[i].m_Y };
            const Point high = a.m_Y < b.m_Y ? a : b, low = a.m_Y < b.m_Y ? b : a;
            const float sign = a.m_Y < b.m_Y ? 1.0f : -1.0f;
            a = b;
            const float upper = Max(high.m_Y, top), lower = Min(low.m_Y, bottom);
            if (upper >= lower)
                continue;
            const float slope = (low.m_X - high.m_X) / (low.m_Y - high.m_Y), d = sign * (lower - upper);
            const float p = Min(Max(high.m_X + (upper - high.m_Y) * slope, 0.0f), limit), q = Min(Max(high.m_X + (lower - high.m_Y) * slope, 0.0f), limit);
            const float left = Min(p, q), right = Max(p, q);
            const int l = static_cast<int>(left);
            int r = static_cast<int>(right);
            r += static_cast<float>(r) < right ? 1 : 0;
            first = l < first ? l : first;
            if (r <= l + 1) {
                const float part = 0.5f * (left + right) - static_cast<float>(l);
                cells[l] += d - d * part;
                cells[l + 1] += d * part;
                last = l + 1 > last ? l + 1 : last;
                continue;
            }
            last = r > last ? r : last;
            const float each = 1.0f / (right - left), in = left - static_cast<float>(l), rest = right - static_cast<float>(r) + 1.0f;
            const float start = 0.5f * each * (1.0f - in) * (1.0f - in), end = 0.5f * each * rest * rest;
            cells[l] += d * start;
            if (r == l + 2) {
                cells[l + 1] += d * (1.0f - start - end);
            } else {
                const float next = each * (1.5f - in);
                cells[l + 1] += d * (next - start);
                for (int x = l + 2; x < r - 1; x++)
                    cells[x] += d * each;
                cells[r - 1] += d * (1.0f - next - static_cast<float>(r - l - 3) * each - end);
            }
            cells[r] += d * end;
        }
        last = last < width - 1 ? last : width - 1;
        if (first > last)
            return;
        from = from < first ? from : first;
        to = to > last + 1 ? to : last + 1;
        float sum = 0.0f;
        for (int x = first; x <= last; x++) {
            sum += cells[x];
            const auto level = static_cast<std::uint8_t>(Min(Abs(sum), 1.0f) * 255.0f + 0.5f);
            ink[x] = level > ink[x] ? level : ink[x];
        }
    }

    /*
     * Rij y van een vorm. Hoe dicht elk punt is, 0..255, komt in ink als dat meer is dan er al stond ; [from, to) groeit mee.
     *
     * Dit moet met zo min mogelijk sommen : in het spel duurde het honderden keren langer dan op een pc (speltest 27-12-2026, 19 toetsen
     * waren na twintig seconden nog niet klaar). Alleen de punten op een rand worden uitgerekend.
     */
    constexpr void InkRow(const Shape& s, int y, int width, std::uint8_t* ink, int& from, int& to) {
        if (y < s.m_First || y >= s.m_Last)
            return;
        if (s.m_Number != 0)
            return InkOutline(s, y, width, ink, from, to);
        const float cy = static_cast<float>(y) + 0.5f;
        float left = 0.0f, right = 0.0f, solidLeft = 1.0f, solidRight = 0.0f;   /* hierbinnen is het zeker helemaal dicht */
        float dy = 0.0f, corner = 0.0f, dx = 0.0f, part = 0.0f;
        if (s.m_Box) {
            dy = Abs(cy - s.m_Ay) - s.m_By;   /* negatief : binnen */
            if (dy >= 0.5f)
                return;
            corner = Max(dy + s.m_Round, 0.0f);
            float in = 0.0f;                  /* zo ver wijkt de rand hier terug door de ronde hoek */
            if (corner > 0.0f) {
                const float outer = s.m_Round + 0.5f, inner = Max(s.m_Round - 0.5f, 0.0f);
                in = s.m_Round - Root(outer * outer - corner * corner);
                solidLeft = s.m_Round - Root(inner * inner - corner * corner) + 0.01f;
            } else {
                in = -0.5f;
                solidLeft = 0.5f;
            }
            left = s.m_Ax - s.m_Bx + in;
            right = s.m_Ax + s.m_Bx - in;
            solidRight = s.m_Ax + s.m_Bx - solidLeft;
            solidLeft = s.m_Ax - s.m_Bx + solidLeft;
            if (dy > -0.5f)
                solidRight = solidLeft - 1.0f;
        } else {
            const float reach = s.m_Round + 0.5f;
            dx = s.m_Bx - s.m_Ax;
            dy = s.m_By - s.m_Ay;
            part = 1.0f / (dx * dx + dy * dy);
            const float middle = s.m_Ax + (cy - s.m_Ay) * dx / dy, wide = reach / (Abs(dy) * Root(part));
            left = Max(Min(s.m_Ax, s.m_Bx) - reach, middle - wide);
            right = Min(Max(s.m_Ax, s.m_Bx) + reach, middle + wide);
        }
        const int first = static_cast<int>(Max(Max(left, s.m_Left) + 0.5f, 0.0f)), last = static_cast<int>(Min(Max(Min(right, s.m_Right) + 0.5f, 0.0f), static_cast<float>(width)));
        if (first >= last)
            return;
        from = from < first ? from : first;
        to = to > last ? to : last;
        int solidFrom = last, solidTo = last;
        if (solidLeft <= solidRight) {
            solidFrom = static_cast<int>(Max(solidLeft + 0.5f, 0.0f));
            solidTo = static_cast<int>(Max(solidRight + 0.5f, 0.0f));
            solidFrom = solidFrom < first ? first : solidFrom > last ? last : solidFrom;
            solidTo = solidTo < solidFrom ? solidFrom : solidTo > last ? last : solidTo;
        }
        const float low = Max(s.m_Round - 0.5f, 0.0f), high = s.m_Round + 0.5f;
        for (int x = first; x < last; x++) {
            if (x == solidFrom)
                for (; x < solidTo; x++)
                    ink[x] = 255;
            if (x >= last)
                break;
            const float cx = static_cast<float>(x) + 0.5f;
            float cover = 0.0f;
            if (s.m_Box) {
                const float ox = Abs(cx - s.m_Ax) - s.m_Bx, side = ox + s.m_Round;
                const float away = side > 0.0f && corner > 0.0f ? Root(side * side + corner * corner) - s.m_Round : Max(ox, dy);
                cover = 0.5f - away;
            } else {
                const float t = Clamp01(((cx - s.m_Ax) * dx + (cy - s.m_Ay) * dy) * part);
                const float ex = cx - s.m_Ax - t * dx, ey = cy - s.m_Ay - t * dy, square = ex * ex + ey * ey;
                if (square >= high * high)
                    continue;
                cover = square <= low * low && s.m_Round >= 0.5f ? 1.0f : 0.5f + s.m_Round - Root(square);
            }
            const auto level = static_cast<std::uint8_t>(Clamp01(cover) * 255.0f + 0.5f);
            ink[x] = level > ink[x] ? level : ink[x];
        }
    }

    /* Rij y van een tekening : each(x, licht, hoe dicht) voor elk punt waar iets komt. Vormen van dezelfde kleur achter elkaar zijn samen
       een vorm : zo wordt een letter niet dikker waar zijn lijnen elkaar raken. */
    template <int MaxWidth, int Capacity, typename Each>
    constexpr void RowOf(const SceneOf<Capacity>& scene, int y, int width, Each&& each) {
        std::uint8_t ink[MaxWidth] = {};
        for (int n = 0; n < scene.m_Count;) {
            const std::uint8_t level = scene.m_Shapes[n].m_Level;
            int from = width, to = 0;
            for (; n < scene.m_Count && scene.m_Shapes[n].m_Level == level; n++)
                InkRow(scene.m_Shapes[n], y, width, ink, from, to);
            for (int x = from; x < to; x++)
                if (const int cover = ink[x]; cover != 0) {
                    ink[x] = 0;
                    each(x, level, cover);
                }
        }
    }

    /* Een vorm met deze kleur haalt weg wat eronder staat. */
    inline constexpr int Hole = 1;

    /* Over wat er al in out staat ; twee bytes per punt : hoe licht, en hoe dicht. */
    template <int Capacity>
    constexpr void Row(const SceneOf<Capacity>& scene, int y, int width, std::uint8_t* out) {
        RowOf<WidestRow>(scene, y, width, [out](int x, int level, int cover) {
            std::uint8_t* point = out + 2 * x;
            if (level == Hole) {
                point[1] = static_cast<std::uint8_t>((point[1] * (255 - cover) + 127) / 255);
                return;
            }
            if (cover == 255 || point[1] == 0) {
                point[0] = static_cast<std::uint8_t>(level);
                point[1] = static_cast<std::uint8_t>(cover);
                return;
            }
            const int under = (point[1] * (255 - cover) + 127) / 255, all = cover + under;
            point[0] = static_cast<std::uint8_t>((level * cover + point[0] * under + all / 2) / all);
            point[1] = static_cast<std::uint8_t>(all);
        });
    }

    /* ---- Een knopplaatje ---- */

    /* Een muis : @ml @mr @mm (knop gevuld), @m4 @m5 (zijknop, met zijn nummer), @mouse (alleen de muis). */
    using IconScene = SceneOf<128>;
    constexpr void DrawMouse(IconScene& s, const char* text, float x, float y, float r) {
        const float halfW = 0.68f * r, halfH = 0.98f * r, round = 0.62f * r, edge = 0.125f * r, pen = 0.06f * r, split = y - 0.12f * r;
        const char which = text[0] == '@' && text[1] == 'm' && text[2] != 'o' ? text[2] : '\0';
        s.Box(x, y, halfW, halfH, round, 255);
        s.Box(x, y, halfW - edge, halfH - edge, round - edge, 0);
        if (which == 'l' || which == 'r')
            s.Piece(x, y, halfW, halfH, round, 255, which == 'l' ? -1e6f : x, which == 'l' ? x : 1e6f, -1e6f, split);
        s.Box(x, split, halfW - edge / 2.0f, pen, 0.0f, 255);                                            /* onder de knoppen */
        if (which == 'm')
            s.Box(x, y - 0.52f * r, 0.17f * r, 0.28f * r, 0.17f * r, 255);
        else
            s.Box(x, (y - halfH + split) / 2.0f, pen, (split - y + halfH) / 2.0f - edge / 2.0f, 0.0f, 255);   /* tussen de knoppen */
        if (which == '4' || which == '5') {
            const char number[2] = { which, '\0' };
            s.Text(number, x, y + 0.40f * r, 0.6f * r, 0.4f * r, 255);
            s.Box(x - 0.80f * r, y + (which == '4' ? 0.24f : -0.16f) * r, 0.14f * r, 0.19f * r, 0.08f * r, 255);
        }
    }

    /* Een plaatje om (x, y) ; r : straal van een ronde knop, in beeldpunten. Wit met de letter eruit : zie Level. */
    constexpr void DrawIcon(IconScene& s, const Icon& icon, float x, float y, float r) {
        s.Clear();
        switch (icon.m_Frame) {
            case Frame::Round:
                s.Disc(x, y, r, 255);
                return s.Text(icon.m_Text, x, y, r, 0.70f * r, 0);
            case Frame::Shoulder:
                s.Box(x, y, 1.05f * r, 0.82f * r, 0.26f * r, 255);
                return s.Text(icon.m_Text, x, y, r, 0.82f * r, 0);
            case Frame::Key:
                s.Box(x, y, 1.05f * r, 0.98f * r, 0.22f * r, 255);
                return s.Text(icon.m_Text, x, y, r, 0.86f * r, 0);
            case Frame::Mouse: return DrawMouse(s, icon.m_Text, x, y, r);
            default: return;
        }
    }

    /* Rij y van een plaatje, een byte per punt : hoe wit het is. */
    template <int Capacity>
    constexpr void IconRow(const SceneOf<Capacity>& scene, int y, int width, std::uint8_t* out) {
        for (int x = 0; x < width; x++)
            out[x] = 0;
        RowOf<64>(scene, y, width, [out](int x, int level, int cover) {
            out[x] = static_cast<std::uint8_t>(cover == 255 ? level : (level * cover + out[x] * (255 - cover) + 127) / 255);
        });
    }

    /* Is dit te tekenen ? Zo niet, dan blijft het plaatje van het spel staan. */
    constexpr bool Drawable(const Icon& icon) {
        if (icon.m_Frame == Frame::None || icon.m_Text[0] == '\0')
            return false;
        if (icon.m_Frame == Frame::Mouse)
            return Same(icon.m_Text, "@ml") || Same(icon.m_Text, "@mr") || Same(icon.m_Text, "@mm") || Same(icon.m_Text, "@m4")
                || Same(icon.m_Text, "@m5") || Same(icon.m_Text, "@mouse");
        if (icon.m_Text[0] == '@')
            return Symbol(icon.m_Text) != nullptr;
        for (const char* c = icon.m_Text; *c != '\0'; c++)
            if (Letter(*c) == nullptr)
                return false;
        return Length(icon.m_Text) <= 5;
    }

}
