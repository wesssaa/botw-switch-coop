#include "../plugin/overlay/source/program/trade_description.hpp"

#include <cassert>
#include <cstring>

int main() {
    char text[96];
    using coop::transfers::DescribeItem;

    DescribeItem(text, sizeof(text), "Champi silencio", 2, 0, 0, 0);
    assert(std::strcmp(text, "2 × Champi silencio") == 0);

    DescribeItem(text, sizeof(text), "Torche", 1, 800, 0, 0);
    assert(std::strcmp(text, "Torche · Dur. 800") == 0);

    DescribeItem(text, sizeof(text), "Épée rouillée", 1, 25, 0x01, 7);
    assert(std::strcmp(text, "Attaque +7 · Dur. 25 · Épée rouillée") == 0);
    DescribeItem(text, sizeof(text), "Épée rouillée", 1, 25, 0x01, 9);
    assert(std::strcmp(text, "Attaque +9 · Dur. 25 · Épée rouillée") == 0);
    DescribeItem(text, sizeof(text), "Épée rouillée", 1, 25, 0x80000002, 7);
    assert(std::strcmp(text, "Durabilité +7 (or) · Dur. 25 · Épée rouillée") == 0);

    DescribeItem(text, sizeof(text), "Arc", 1, 40, 0x10, 5);
    assert(std::strcmp(text, "Tirs ×5 · Dur. 40 · Arc") == 0);
    DescribeItem(text, sizeof(text), "Bouclier", 1, 50, 0x100, 8);
    assert(std::strcmp(text, "Garde +8 · Dur. 50 · Bouclier") == 0);

    DescribeItem(text, sizeof(text), "Arc", 1, 40, 0x40, 0);
    assert(std::strcmp(text, "Tir rapide · Dur. 40 · Arc") == 0);
    DescribeItem(text, sizeof(text), "Bouclier", 1, 50, 0x81, 3);
    assert(std::strcmp(text, "Bonus 81/3 · Dur. 50 · Bouclier") == 0);
}
