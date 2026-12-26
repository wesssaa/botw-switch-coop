// Test van korok_wait.hpp : bij het compileren al uitgevoerd (static_assert).
#include "../plugin/overlay/source/program/korok_wait.hpp"

using namespace coop::korok_wait;

// Vlakbij : zolang wij er staan. Weggelopen : meteen.
static_assert([] {
    Waits w;
    return w.Hold(1, 3.0f, 1000) && w.Hold(1, 5.9f, 1000 + 10 * FarMs) && !w.Hold(1, 41.0f, 1001 + 10 * FarMs);
}());
// Blokpuzzel op 11 m : een poosje wachten, daarna het zaadje.
static_assert([] {
    Waits w;
    return w.Hold(1, 11.0f, 1000) && w.Hold(1, 11.0f, 999 + FarMs) && !w.Hold(1, 11.0f, 1000 + FarMs);
}());
// Niet geladen of ver weg : meteen, ook met drie Koroks van drie vrienden door elkaar.
static_assert([] {
    Waits w;
    return !w.Hold(1, -1.0f, 1000) && w.Hold(2, 20.0f, 1000) && !w.Hold(3, 100.0f, 1000) && w.Hold(4, 20.0f, 9000)
        && !w.Hold(2, 20.0f, 1000 + FarMs) && w.Hold(4, 20.0f, 1000 + FarMs);
}());

int main() { return 0; }
