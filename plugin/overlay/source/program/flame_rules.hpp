#pragma once

/*
 * Waar aan een wapen of pijl het vuur zit, en wanneer twee ervan elkaar raken (weapons.cpp). Vormen : reeks "Chemical" in de
 * bphysics van alle houten en vlammende Weapon_*-packs en van NormalArrow (RomFS 1.9.0), in meters, langs de as van het wapen.
 */
namespace coop::flame_rules {

    struct Shape {
        float m_A[3] = {}, m_B[3] = {}; /* uiteinden */
        float m_Radius = 0.0f;          /* 0 = geen vorm */
        float m_Extra = 0.0f;           /* zo ver buiten zijn rand vat dit nog vlam */
    };

    /* Het spel laat vuur 0,3 m buiten zijn rand reiken (system.bchmres, fire_extra_radius). Een schild niet : keuze, anders
       verbrandt het al als je gewoon naast je partner staat. */
    inline constexpr float ExtraRadius = 0.3f;

    /* Een vlam van de partner warmt zoals een warm veld van het spel (main+0x10f3c60) : naar 39 graden toe met de wortel van
       hoe dichtbij hij is. Bereik en grens zijn keuzes ; boven 20 graden heeft niemand warmte nodig. */
    inline constexpr float WarmReach = 3.0f, WarmMost = 20.0f;
    constexpr float WarmedBy(float felt, float distance) {
        if (!(felt < WarmMost) || !(distance < WarmReach))
            return felt;
        const float near = distance <= 0.0f ? 1.0f : 1.0f - distance / WarmReach;
        const float warm = felt + (39.0f - felt) * __builtin_sqrtf(near);
        return warm < WarmMost ? warm : WarmMost;
    }

    constexpr bool Has(const char* text, const char* part) {
        for (; *text != '\0'; text++) {
            int i = 0;
            while (part[i] != '\0' && text[i] == part[i])
                i++;
            if (part[i] == '\0')
                return true;
        }
        return false;
    }

    constexpr Shape Along(float from, float to, float radius) {
        Shape s;
        s.m_A[2] = from;
        s.m_B[2] = to;
        s.m_Radius = radius;
        s.m_Extra = ExtraRadius;
        return s;
    }

    /* Geen bogen : die vatten in het spel pas bij 500 graden vlam (hout bij 250), en je houdt er juist pijlen mee in het vuur. */
    constexpr Shape ShapeOf(const char* name) {
        if (name == nullptr || Has(name, "Sheath") || Has(name, "sheath") || Has(name, "Bow"))
            return {};
        if (Has(name, "NormalArrow"))
            return Along(-0.2f, 1.0f, 0.1f);
        if (Has(name, "Weapon_Sword_043")) /* fakkel : alleen de kop */
            return Along(0.8f, 0.8f, 0.3f);
        if (Has(name, "Weapon_Sword_051") || Has(name, "Weapon_Sword_059")) /* boemerang en soeplepel */
            return Along(0.2f, 0.5f, 0.1f);
        if (Has(name, "Weapon_Sword_"))
            return Along(0.3f, 0.8f, 0.3f);
        if (Has(name, "Weapon_Lsword_"))
            return Along(0.1f, 1.4f, 0.3f);
        if (Has(name, "Weapon_Spear_"))
            return Along(1.5f, 2.1f, 0.3f);
        if (Has(name, "Weapon_Shield_")) {
            Shape s;
            s.m_A[0] = s.m_B[0] = 0.145f;
            s.m_A[1] = s.m_B[1] = -0.1f;
            s.m_Radius = 0.3f;
            return s;
        }
        return {};
    }

    /* Vorm in de wereld ; m : matrix 3x4 (rijen) van het wapen. */
    constexpr Shape Place(const Shape& s, const float m[12]) {
        Shape out = s;
        for (int r = 0; r < 3; r++) {
            out.m_A[r] = m[r * 4] * s.m_A[0] + m[r * 4 + 1] * s.m_A[1] + m[r * 4 + 2] * s.m_A[2] + m[r * 4 + 3];
            out.m_B[r] = m[r * 4] * s.m_B[0] + m[r * 4 + 1] * s.m_B[1] + m[r * 4 + 2] * s.m_B[2] + m[r * 4 + 3];
        }
        return out;
    }

    constexpr float Clamp01(float v) { return v < 0.0f ? 0.0f : v > 1.0f ? 1.0f : v; }

    /* Kleinste afstand in het kwadraat tussen twee lijnstukken (een lijnstuk mag een punt zijn). */
    constexpr float Dist2(const Shape& p, const Shape& q) {
        float d1[3] = {}, d2[3] = {}, r[3] = {};
        float a = 0, e = 0, f = 0, b = 0, c = 0;
        for (int i = 0; i < 3; i++) {
            d1[i] = p.m_B[i] - p.m_A[i];
            d2[i] = q.m_B[i] - q.m_A[i];
            r[i] = p.m_A[i] - q.m_A[i];
            a += d1[i] * d1[i];
            e += d2[i] * d2[i];
            f += d2[i] * r[i];
            b += d1[i] * d2[i];
            c += d1[i] * r[i];
        }
        constexpr float Eps = 1e-6f;
        float s = 0, t = 0;
        if (a <= Eps) {
            t = e <= Eps ? 0.0f : Clamp01(f / e);
        } else if (e <= Eps) {
            s = Clamp01(-c / a);
        } else {
            const float denom = a * e - b * b;
            s = denom > Eps ? Clamp01((b * f - c * e) / denom) : 0.0f;
            t = (b * s + f) / e;
            if (t < 0.0f || t > 1.0f) {
                t = Clamp01(t);
                s = Clamp01((b * t - c) / a);
            }
        }
        float sum = 0;
        for (int i = 0; i < 3; i++) {
            const float d = r[i] + d1[i] * s - d2[i] * t;
            sum += d * d;
        }
        return sum;
    }

    constexpr bool IsTorch(const char* name) { return name != nullptr && Has(name, "Weapon_Sword_043"); }

    /*
     * Een fakkel die uit is vat ook vlam als hij er vlakbij is : Link houdt een brandende fakkel hoog en een gedoofde laag (gemeten
     * 23-12-2026 : koppen op ruim 2 m en 0,5 m). Alleen de fakkel : een tak of schild zou anders zomaar opbranden.
     */
    inline constexpr float TorchFlat = 1.0f, TorchHeight = 2.3f; /* m, tussen vlam en kop */

    constexpr bool TorchNear(const Shape& flame, const Shape& torch) {
        if (flame.m_Radius <= 0.0f || torch.m_Radius <= 0.0f)
            return false;
        const auto low = [](const Shape& s) { return s.m_A[1] < s.m_B[1] ? s.m_A[1] : s.m_B[1]; };
        const auto high = [](const Shape& s) { return s.m_A[1] < s.m_B[1] ? s.m_B[1] : s.m_A[1]; };
        if (low(flame) - high(torch) > TorchHeight || low(torch) - high(flame) > TorchHeight)
            return false;
        Shape a = flame, b = torch;
        a.m_A[1] = a.m_B[1] = b.m_A[1] = b.m_B[1] = 0.0f;
        return Dist2(a, b) <= TorchFlat * TorchFlat;
    }

    /* Zwaai : de kop beweegt snel t.o.v. Link zelf (rennen telt dus niet). rel : kop t.o.v. Link, nu en frames spelbeelden terug. */
    inline constexpr float SwingSpeed = 5.0f; /* m/s, keuze */
    constexpr bool Swings(const float before[3], const float now[3], int frames) {
        float d2 = 0.0f;
        for (int i = 0; i < 3; i++)
            d2 += (now[i] - before[i]) * (now[i] - before[i]);
        const float need = SwingSpeed * static_cast<float>(frames) / 30.0f;
        return frames > 0 && frames <= 6 && d2 >= need * need;
    }
    /* Weg van de kop tussen twee metingen, als vorm in de wereld. */
    constexpr Shape Path(const Shape& before, const Shape& now) {
        Shape s = now;
        for (int i = 0; i < 3; i++)
            s.m_A[i] = before.m_A[i];
        return s;
    }

    /* Raakt de vlam (flame) dit ding (thing) ? Allebei in de wereld. */
    constexpr bool Touches(const Shape& flame, const Shape& thing) {
        if (flame.m_Radius <= 0.0f || thing.m_Radius <= 0.0f)
            return false;
        const float reach = flame.m_Radius + thing.m_Radius + thing.m_Extra;
        return Dist2(flame, thing) <= reach * reach;
    }

}
