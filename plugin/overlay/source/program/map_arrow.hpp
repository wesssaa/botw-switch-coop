#pragma once

#include <cstdint>

/*
 * De pijl van de partner op de kaart en de minimap laten meedraaien met waar hij heen kijkt. Een stempel van het spel
 * kent geen hoek : alle stempels worden door een paneel (« MassDrawOn ») getekend, elk met een matrix zonder draaiing.
 * Wij draaien alleen de matrix van onze eigen stempel, vlak voor het spel hem tekent. Geen extra tekenwerk. De kleur is een
 * van de waarden waarmee het spel elke stempel tekent (die van het materiaal) : onze stempels krijgen die van hun speler.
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

    /* De minimap draait mee met de camera (boven = waar de camera heen kijkt), de grote kaart niet (boven = noord). Stand op
       het scherm van een richting in de wereld, met `up` de richting die boven ligt. */
    constexpr Turn OnScreen(const Turn& world, const Turn& up) {
        return { world.m_Cos * up.m_Cos + world.m_Sin * up.m_Sin, world.m_Sin * up.m_Cos - world.m_Cos * up.m_Sin };
    }

    /* Tot hoeveel meter van Link het spel een stempel op de minimap tekent (0 : onbruikbare stand). Hangt af van de zoom :
       ~157 m gewoon, ~439 m als de minimap ruimer is (motor, onbekend gebied). */
    constexpr float ViewMeters(float radius, float pane, float scale, float base) {
        const float unitsPerMeter = scale * base * pane;
        if (!(radius > 1.0f && radius < 2000.0f && unitsPerMeter > 0.001f && unitsPerMeter < 100.0f))
            return 0.0f;
        return radius / unitsPerMeter;
    }

    /* Delen van ViewMeters. De stempel van de punt ligt ruim binnen het zicht, zodat het spel hem altijd tekent, ook terwijl het
       inzoomt ; bij het tekenen gaat hij precies naar de rand. Verschil tussen worden en blijven : niet knipperen. */
    constexpr float DotFrom = 0.94f;
    constexpr float DotUntil = 0.905f;
    constexpr float DotStampAt = 0.88f;

    /* De hele punt binnen de rand, er net tegenaan (24-12-2026 : met zijn midden op de rand stak hij half buiten het rondje, goed
       te zien op de donkere kaart van onbekend gebied). Straal van de punt : 4,7 eenheden bij een rondje van 79. */
    constexpr float RimOffset = -4.7f;

    /* Matrix van de punt : alleen de plaats, langs de lijn uit het midden naar de rand. (x, y) is de plek die het spel zelf voor
       deze stempel uitrekende, vanuit het midden van de minimap, voor de schaal van het kaartpaneel. */
    constexpr void ToRim(float m[12], float x, float y, float pane, float radius) {
        const float dx = x * pane, dy = y * pane, sq = dx * dx + dy * dy;
        if (!(sq > 1.0f && sq < 1.0e8f))
            return;
        float r = sq;
        for (int i = 0; i < 24; i++)
            r = 0.5f * (r + sq / r);
        const float k = (radius + RimOffset) / r - 1.0f;
        m[3] += dx * k;
        m[7] += dy * k;
    }

    void Install();

    /* Elk beeld (map_marker) : wat er boven ligt. minimap : de richting van de camera, anders het noorden. */
    void SetUp(bool minimap);

    /* Onze stempels, elk met een eigen vak : de spelers (players.hpp) en de punten onder hun kaartspelden. Alles hieronder elk
       beeld (map_marker) ; stamp 0 : geen. color : 0xRRGGBB, alleen voor deze stempel. */
    constexpr int Stamps = 8;

    /* Straal en schaal van de minimap (game::MinimapView). */
    void SetView(float radius, float pane);

    /* De pijl, met de kijkrichting van de speler. */
    void SetArrow(int slot, std::uintptr_t stamp, float forwardX, float forwardZ, std::uint32_t color);

    /* De punt ; edge : op de rand van de minimap. */
    void SetDot(int slot, std::uintptr_t stamp, bool edge, std::uint32_t color);

}
