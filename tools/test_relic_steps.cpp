// Test van relic_steps.hpp : de vier Beesten samen afvinken. Alles bij het compileren (static_assert), en een keer als programma.
#include "../plugin/overlay/source/program/relic_steps.hpp"

using namespace coop::relic_steps;

// Kleine wereld : elke vlag die in de tabel voorkomt, met zijn waarde. Een vlag die nooit gezet werd staat op 0.
struct World {
    std::uint32_t m_Hash[160] = {};
    bool m_Value[160] = {};
    int m_Count = 0, m_Puts = 0, m_Steps = 0;
    std::uint32_t m_Last = 0;

    constexpr bool Get(std::uint32_t h) const {
        for (int i = 0; i < m_Count; i++)
            if (m_Hash[i] == h)
                return m_Value[i];
        return false;
    }
    constexpr void Set(std::uint32_t h, bool v) {
        for (int i = 0; i < m_Count; i++)
            if (m_Hash[i] == h) {
                m_Value[i] = v;
                return;
            }
        m_Hash[m_Count] = h;
        m_Value[m_Count++] = v;
    }
    constexpr void Set(const char* n, bool v = true) { Set(Hash(n), v); }
    constexpr bool On(const char* n) const { return Get(Hash(n)); }
    constexpr auto Is() const { return [this](std::uint32_t h, bool v) { return Get(h) == v; }; }
    constexpr void Take(const char* step) {
        const World before = *this;
        Apply(RowOf(Hash(step)), before.Is(), [this](std::uint32_t h, bool v, bool isStep) {
            m_Puts++;
            m_Steps += isStep;
            m_Last = h;
            Set(h, v);
        });
    }
    constexpr int Want(const char* step, int beast) const { return Target(1u << RowOf(Hash(step)), beast, Is()); }
};

// Elke rij : eigen Beest, op volgorde, geen dubbele stap, geen vlag twee keer in een rij, geen stap bij de bijvlaggen.
static_assert([] {
    for (int i = 0; i < RowCount; i++) {
        if (Rows[i].m_Beast < 0 || Rows[i].m_Beast > 3 || (i > 0 && Rows[i].m_Beast < Rows[i - 1].m_Beast) || RowOf(Rows[i].m_Step) != i
            || IsAlone(Rows[i].m_Step))
            return false;
        for (int a = 0; a < MaxPuts; a++) {
            if (Rows[i].m_Puts[a].m_Hash == 0)
                continue;
            if (RowOf(Rows[i].m_Puts[a].m_Hash) >= 0)
                return false;
            for (int b = a + 1; b < MaxPuts; b++)
                if (Rows[i].m_Puts[a].m_Hash == Rows[i].m_Puts[b].m_Hash)
                    return false;
        }
    }
    return true;
}());
// Alleen de laatste stap voor het Beest opent het reispunt.
static_assert([] {
    for (int i = 0; i < RowCount; i++)
        if (Rows[i].m_Location != (i == LastRow(Rows[i].m_Beast)))
            return false;
    return true;
}());

// Sessie van 28-12 : de ander zoekt Yunobo, wij hebben alleen het begin.
static_assert([] {
    World w;
    if (w.Want("Fire_Relic_NorthMine", 2) != RowOf(Hash("Fire_Relic_NorthMine")) || w.Want("Fire_Relic_NorthMine", 1) != -1)
        return false;
    w.Take("Fire_Relic_NorthMine");
    return w.On("Fire_Relic_NorthMine") && w.m_Puts == 1 && w.Want("Fire_Relic_NorthMine", 2) == -1; /* niet nog een keer */
}());

// Laat erbij : alle stappen ervoor gaan mee, de stappen zelf als laatste, en een latere rij wint (Bridge_Cannon gaat aan en weer uit).
static_assert([] {
    World w;
    w.Take("Fire_Relic_BattlePlaying");
    return w.On("Fire_Relic_NorthMine") && w.On("Fire_Relic_Storage") && w.On("Fire_Relic_GoGoronCity") && w.On("Fire_Relic_GoDeathMt")
        && w.On("Fire_Relic_Bridge") && w.On("Fire_Relic_BattlePlaying") && w.On("Fire_Relic_DeathBridgeONOFF")
        && w.On("Fire_Relic_GoDeathMt_EnemyDie") && !w.On("Fire_Relic_Bridge_Cannon") && w.m_Steps == 6
        && w.m_Last == Hash("Fire_Relic_BattlePlaying");
}());

// Wat hier zelf al gedaan is, blijft staan : een eigen afgevuurd kanon van na de brug verandert niet door een oudere stap.
static_assert([] {
    World w;
    w.Take("Fire_Relic_Bridge");
    w.Set("Fire_Relic_Bridge_Cannon");
    w.m_Puts = 0;
    if (w.Want("Fire_Relic_GoDeathMt", 2) != -1)
        return false;
    w.Take("Fire_Relic_BattlePlaying");
    return w.On("Fire_Relic_Bridge_Cannon") && w.m_Steps == 6;
}());

// Eigen tocht : wachten. Vuurt de ander het derde kanon af, dan is ook onze tocht klaar en blijft er geen verbod staan.
static_assert([] {
    World w;
    w.Take("Fire_Relic_GoDeathMt");
    w.Set("Fire_Relic_NPC020_Follow");
    w.Set("WarpProhibition");
    if (MayApply(RowOf(Hash("Fire_Relic_Bridge")), w.Is()) != Go::Wait || MayApply(RowOf(Hash("Fire_Relic_BattlePlaying")), w.Is()) != Go::EndEscort)
        return false;
    w.Take("Fire_Relic_BattlePlaying");
    for (const std::uint32_t h : EscortEnds)
        w.Set(h, false);
    return !w.On("WarpProhibition") && !w.On("Fire_Relic_NPC020_Follow") && !IsBusy(2, w.Is());
}());
static_assert([] {
    World w;
    const int wind = RowOf(Hash("Wind_Relic_BattleFinished")), water = RowOf(Hash("Water_Relic_Step4")), naboris = RowOf(Hash("Electric_Relic_Invasion"));
    if (MayApply(wind, w.Is()) != Go::Now || MayApply(water, w.Is()) != Go::Now || MayApply(naboris, w.Is()) != Go::Now)
        return false;
    w.Set("SaveProhibition"); /* midden in een gevecht */
    return MayApply(wind, w.Is()) == Go::Wait && MayApply(water, w.Is()) == Go::Wait && MayApply(naboris, w.Is()) == Go::Wait;
}());

// Ruta : Step3 nooit los, wel samen met Step2 en het einde van de regen.
static_assert(IsAlone(Hash("Water_Relic_Step3")) && RowOf(Hash("Water_Relic_Step3")) == -1);
static_assert([] {
    World w;
    w.Take("Water_Relic_Step4");
    return w.On("Water_Relic_Step2") && w.On("Water_Relic_Step3") && w.On("Water_Relic_RainStop") && w.On("Water_Relic_Step1_2");
}());

// Naboris : begint de ander het gevecht, dan staat Riju bij ons klaar ; is het gewonnen, dan niet meer.
static_assert([] {
    World w;
    w.Take("Electric_Relic_Strategy");
    if (!w.On("Electric_Relic_SunazarashiRouge") || w.On("Demo347_2RougeGenFlg") || w.On("Electric_Relic_Invasion"))
        return false;
    w.Take("Electric_Relic_Invasion");
    return !w.On("Electric_Relic_SunazarashiRouge") && w.On("Electric_Relic_Invasion");
}());

// Elke stap van relic_news die geen begin of einde is, staat ook hier (anders melden we iets dat we niet afvinken).
static_assert(RowOf(Hash("Wind_Relic_Activated")) == -1 && RowOf(Hash("Fire_Relic_Finished")) == -1);

int main() { return 0; }
