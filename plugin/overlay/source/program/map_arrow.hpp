#pragma once

#include <cstdint>

/*
 * De pijl van de partner op de kaart en de minimap laten meedraaien met waar hij heen kijkt. Een stempel van het spel
 * kent geen hoek : alle stempels worden door een paneel (« MassDrawOn ») getekend, elk met een matrix zonder draaiing.
 * Wij draaien alleen de matrix van onze eigen stempel, vlak voor het spel hem tekent. Geen extra tekenwerk.
 */
namespace coop::map_arrow {

    /* Hoek (draaimatrix) uit de kijkrichting van de partner : (x, z) van zijn « voor »-as. */
    struct Turn {
        float m_Cos = 1.0f;
        float m_Sin = 0.0f;
    };

    /* Kaart : noord (-Z) boven, oost (+X) rechts, y omhoog. De pijl wijst zonder draaiing naar boven. false : hij kijkt
       (bijna) recht omhoog of omlaag, dan de vorige hoek houden. */
    constexpr bool FromForward(float x, float z, Turn& out) {
        const float sq = x * x + z * z;
        if (!(sq > 0.01f))
            return false;
        float r = sq > 1.0f ? sq : 1.0f;   /* wortel (Newton) : ook in de test zonder spel te gebruiken */
        for (int i = 0; i < 12; i++)
            r = 0.5f * (r + sq / r);
        out.m_Cos = -z / r;
        out.m_Sin = -x / r;
        return true;
    }

    /* Rustig naar de nieuwe hoek (k 0..1), langs de kortste kant. */
    constexpr Turn Toward(const Turn& from, const Turn& to, float k) {
        Turn mid;
        /* Bijna omgekeerd : het midden van de lijn heeft geen richting, dan eerst een kwartslag opzij. */
        const bool opposite = from.m_Cos * to.m_Cos + from.m_Sin * to.m_Sin < -0.95f;
        const float tc = opposite ? -from.m_Sin : to.m_Cos, ts = opposite ? from.m_Cos : to.m_Sin;
        const float c = from.m_Cos + (tc - from.m_Cos) * k, s = from.m_Sin + (ts - from.m_Sin) * k;
        return FromForward(-s, -c, mid) ? mid : to;
    }

    /* Matrix 3x4 (rij voor rij) van een vierkant : alleen de draaiing, de plaats blijft. */
    constexpr void Rotate(float m[12], const Turn& t) {
        const float w = m[0], h = m[5];
        m[0] = t.m_Cos * w;
        m[1] = -t.m_Sin * h;
        m[4] = t.m_Sin * w;
        m[5] = t.m_Cos * h;
    }

    void Install();

    /* Elk beeld (map_marker) : onze stempel met de pijl (0 : geen) en de richting van de partner. */
    void Set(std::uintptr_t stamp, float forwardX, float forwardZ);

}
