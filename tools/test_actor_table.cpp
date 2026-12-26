/* Regels van actor_table.hpp : dezelfde antwoorden als de gesorteerde lijst en het aflopen van voorheen, bij duizenden beelden
   met acteurs die komen, gaan en elkaars adres overnemen. c++ -std=c++20 tools/test_actor_table.cpp */
#include "../plugin/overlay/source/program/actor_table.hpp"

#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <memory>
#include <random>
#include <set>
#include <vector>

#define CHECK(x) do { if (!(x)) { std::printf("FOUT regel %d : %s\n", __LINE__, #x); std::exit(1); } } while (0)

struct Actor {
    std::uintptr_t m_At;
    std::uint32_t m_Id;
    char m_Name[64];
};

int g_Asked = 0;
bool IsEnemy(const char* n) { g_Asked++; return std::strncmp(n, "Enemy_", 6) == 0; }
bool IsTree(const char* n) { return std::strncmp(n, "Obj_Tree", 8) == 0; }

template<std::size_t Size>
void Run(int most, bool unknownIds, bool mayFill) {
    const auto table = std::make_unique<coop::ActorTable<Size>>();
    auto& t = *table;
    std::mt19937 rng(7);
    std::vector<Actor> list;
    std::set<std::uintptr_t> before, now;
    std::uint32_t next = 1;
    const char* names[] = { "Enemy_Bokoblin_Junior", "Enemy_Keese", "Obj_TreeOak_A_01", "FldObj_Rock", "Item_Ore_A", "Obj_TreeApple" };
    bool filled = false;
    g_Asked = 0;
    long passes = 0;
    for (int frame = 0; frame < 4000; frame++) {
        if (frame % 700 == 699)
            list.clear(); /* laden */
        for (int k = 0; k < 6 && !list.empty(); k++)
            if (rng() % 3 == 0)
                list.erase(list.begin() + rng() % list.size());
        while (static_cast<int>(list.size()) < most && rng() % 40 != 0) {
            Actor a {};
            a.m_At = 0x2100000000ull + (rng() % (most * 2)) * 0x1450ull; /* weinig adressen : vaak hergebruikt */
            if (std::any_of(list.begin(), list.end(), [&](const Actor& o) { return o.m_At == a.m_At; }))
                continue;
            a.m_Id = unknownIds ? 0 : next++;
            std::strcpy(a.m_Name, names[rng() % 6]);
            list.push_back(a);
        }
        before = now;
        now.clear();
        t.Begin();
        std::vector<std::uint16_t> slots;
        for (const Actor& a : list) {
            if (t.WasListed(a.m_At))
                CHECK(before.count(a.m_At));     /* nooit ten onrechte */
            else
                CHECK(!before.count(a.m_At) || filled);
            slots.push_back(t.Add(a.m_At, a.m_Id, a.m_Name));
            now.insert(a.m_At);
        }
        filled = !t.Sure();
        CHECK(mayFill || !filled);
        for (std::size_t i = 0; i < list.size(); i++) {
            CHECK(t.Passes(slots[i], 0, IsEnemy, list[i].m_Name) == (std::strncmp(list[i].m_Name, "Enemy_", 6) == 0));
            CHECK(t.Passes(slots[i], 63, IsTree, list[i].m_Name) == IsTree(list[i].m_Name));
            CHECK(t.Passes(slots[i], -1, IsTree, list[i].m_Name) == IsTree(list[i].m_Name));
            passes++;
        }
        if (t.Sure())
            for (int k = 0; k < most * 2; k++) {
                const std::uintptr_t at = 0x2100000000ull + k * 0x1450ull;
                CHECK(t.Listed(at) == (now.count(at) != 0));
            }
        CHECK(!t.Listed(0));
    }
    std::printf("tabel %zu, tot %d acteurs : %d van %ld namen echt vergeleken%s\n", Size, most, g_Asked, passes, mayFill ? " (vol)" : "");
    CHECK(unknownIds || mayFill || g_Asked < passes / 20);
}

int main() {
    Run<2048>(380, false, false);
    Run<2048>(900, false, false);
    Run<2048>(380, true, false);  /* volgnummer onbekend : niets onthouden, wel goed */
    Run<64>(200, false, true);    /* te klein : de beller hoort het, en de namen blijven kloppen */
    std::puts("actor_table : goed");
}
