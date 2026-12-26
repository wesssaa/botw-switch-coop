#pragma once

#include <cstdint>

/*
 * De schokgolf op de grond (oranje ster met een ring) van een zware klap : opgeladen slag met een tweehandig wapen, en wat het spel
 * er verder een geeft. Bij Link is dat geen effect van hemzelf maar een losse acteur, PlayerShockWave, die zijn wapen klaar heeft
 * en bij de klap wekt (main+0x7b1330 -> 0x7b2460). Die acteur slaat ook ; de pop krijgt daarom alleen het beeld en het geluid
 * ervan, op een kopie zonder natuurkunde of AI (CoopShock, tools/build_puppet.py). Zonder dat bestand gebeurt er niets.
 * Reist als ACT 200..239 ; een oudere module kent die codes niet en doet dan niets.
 */
namespace coop::shock {

    constexpr unsigned FirstCode = 200, LastCode = 239;
    /* Grootte volgens het spel. ELink wisselt van beeld bij 0,5 en 3, SLink van geluid bij 0,2, 0,5 en 2. */
    constexpr float Scales[] = { 0.25f, 0.5f, 1.0f, 1.5f, 2.0f, 2.5f, 3.0f, 4.0f, 5.0f, 6.0f };
    constexpr unsigned ScaleCount = sizeof(Scales) / sizeof(Scales[0]);
    constexpr unsigned Steps = 4; /* hele meters voor zijn voeten : 0 .. 3 */
    static_assert(FirstCode + ScaleCount * Steps - 1 == LastCode);

    constexpr bool IsCode(unsigned code) { return code >= FirstCode && code <= LastCode; }
    constexpr unsigned CodeFor(float scale, float ahead) {
        unsigned s = 0;
        while (s + 1 < ScaleCount && Scales[s + 1] <= scale + 0.001f)
            s++;
        const unsigned d = ahead < 0.5f ? 0 : ahead >= static_cast<float>(Steps - 1) ? Steps - 1 : static_cast<unsigned>(ahead + 0.5f);
        return FirstCode + s * Steps + d;
    }
    constexpr float ScaleOf(unsigned code) { return Scales[(code - FirstCode) / Steps]; }
    constexpr float AheadOf(unsigned code) { return static_cast<float>((code - FirstCode) % Steps); }
    static_assert(ScaleOf(CodeFor(1.0f, 2.2f)) == 1.0f && AheadOf(CodeFor(1.0f, 2.2f)) == 2.0f && ScaleOf(CodeFor(2.99f, 0)) == 2.5f
        && ScaleOf(CodeFor(3.0f, -1.0f)) == 3.0f && CodeFor(0.1f, -5.0f) == FirstCode && CodeFor(99.0f, 99.0f) == LastCode
        && ScaleOf(CodeFor(0.49f, 0)) < 0.5f);

    void Install();
    /* Code van een klap van onze Link die nog gemeld moet worden, 0 : geen. Netwerkdraad. */
    unsigned TakeLocal();
    /* De pop die hier staat (wereldmatrix 3x4) deelt zo'n klap uit. Spelthread. */
    void Show(const float (&puppet)[12], unsigned code);
    /* Elk beeld, een keer voor alle pops samen. Spelthread. */
    void OnFrame();

}
