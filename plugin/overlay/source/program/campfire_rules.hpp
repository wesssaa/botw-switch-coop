#pragma once

#include <cstdint>

/*
 * Regels voor het doven en overnemen van kampvuren (campfire.cpp), zonder afhankelijkheden (tools/test_campfire_rules.cpp).
 *
 * De doof-functie van het spel vraagt alleen "uit" aan. Ze verbiedt niet dat het hout daarna weer vlam vat (gloeiend gras,
 * een vuur ernaast, een eigen begin met vuur). Gedoofd hout is daarom eerst een tijd onbrandbaar, zoals het spel zelf ook
 * doet (main+0xba6e9c, main+0xb87afc). Vat het vlak na die tijd weer vlam, dan deed niemand dat : opnieuw, en langer.
 */
namespace coop::campfire {

    constexpr std::uint64_t DampFrames = 150;     /* ~5 s onbrandbaar na het doven */
    constexpr std::uint64_t MaxDampFrames = 2400;
    constexpr std::uint64_t RelitFrames = 30;     /* zo kort erna weer aan : vanzelf, geen speler */

    enum class DampStep { Wait, Lift, Again, Done };

    /* until : tot dan onbrandbaar ; liftedAt : sinds wanneer weer brandbaar, 0 = nog niet. */
    constexpr DampStep NextDamp(std::uint64_t now, std::uint64_t until, std::uint64_t liftedAt, bool burning) {
        if (liftedAt == 0)
            return now >= until ? DampStep::Lift : DampStep::Wait;
        if (now - liftedAt > RelitFrames)
            return DampStep::Done;
        return burning ? DampStep::Again : DampStep::Wait;
    }

    constexpr std::uint64_t LongerDamp(std::uint64_t span) {
        return span * 2 < MaxDampFrames ? span * 2 : MaxDampFrames;
    }

    /* Mag een kopie zonder maker ons eigen hout worden ? Nooit als hij als laatste zei dat het uit of op is. */
    constexpr bool MayAdopt(std::uint64_t freeFrames, std::uint64_t adoptFrames, bool makerOut) {
        return !makerOut && freeFrames > adoptFrames;
    }

}
