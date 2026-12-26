#pragma once

/*
 * Meethulp, alleen in de testbouw COOP_TEST_KIT : hoeveel loopt het wapen in de rechterhand van de eerste pop achter, en kan het
 * bijgewerkt worden nadat het spel de pop heeft doorgerekend (klaar\v12b-zwaard-achter.md, voorstel A) ? Verandert niets aan het beeld.
 * De proef verlegt een aanroep (main+0x151fc30) en kost dus geen plek in de reserve voor haken.
 */
namespace coop::sword_probe {

#ifdef COOP_TEST_KIT
    void Install();
    /* Spelthread, elk beeld, net voor weapons.cpp het wapen neerzet : de hand die hij las (t.o.v. de pop), en waar het wapen komt. */
    void OnFrame(unsigned long puppet, const float* puppetMtx, unsigned long weapon, const float* hand, const float* world);
#else
    inline void Install() {}
    inline void OnFrame(unsigned long, const float*, unsigned long, const float*, const float*) {}
#endif

}
