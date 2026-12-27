#pragma once

/* Geladen plaatjes van het spel vinden. Alleen lezen, en elk adres wordt eerst nagekeken. */
#include "game.hpp"

#include <cstddef>
#include <cstdint>
#include <cstring>

namespace coop::icon_memory {

    template <typename T>
    inline bool Get(std::uintptr_t address, T& out) {
        if (address < 0x10000 || (address & (alignof(T) - 1)) != 0 || !coop::game::CanReadMemory(address, sizeof(T)))
            return false;
        std::memcpy(&out, reinterpret_cast<const void*>(address), sizeof(T));
        return true;
    }

    /* Wijzer op dit adres, of 0. */
    inline std::uintptr_t Follow(std::uintptr_t address) {
        std::uintptr_t to = 0;
        return Get(address, to) && to >= 0x10000 && (to & 7) == 0 ? to : 0;
    }

    inline bool Magic(std::uintptr_t address, const char* magic) {
        std::uint32_t have = 0, want = 0;
        std::memcpy(&want, magic, sizeof(want));
        return Get(address, have) && have == want;
    }

    /* Beeldpunten van een plaatje in een geladen BNTX ; 0 als het er niet is of er anders uitziet dan we kennen. name nullptr : het eerste.
       hint : daar stond het de vorige keer (er zitten honderden plaatjes in). */
    inline std::uintptr_t FindPixels(std::uintptr_t file, const char* name, std::uint32_t& hint, std::uint32_t format, std::uint32_t width, std::uint32_t height,
        std::uint32_t blockBits, std::uint32_t size) {
        std::uint32_t count = 0;
        if (!Magic(file, "BNTX") || !Magic(file + 0x20, "NX  ") || !Get(file + 0x24, count) || count == 0 || count > 4000)
            return 0;
        const auto table = Follow(file + 0x28);
        for (std::uint32_t i = 0; table != 0 && i < (name != nullptr ? count : 1); i++) {
            const std::uint32_t index = name != nullptr ? (hint + i) % count : 0;
            const auto info = Follow(table + 8 * index);
            if (info == 0 || !Magic(info, "BRTI"))
                return 0;
            if (name != nullptr) {
                std::uintptr_t text = 0;
                const std::size_t length = std::strlen(name);
                if (!Get(info + 0x60, text) || !coop::game::CanReadMemory(text, length + 3))
                    return 0;
                if (std::memcmp(reinterpret_cast<const char*>(text) + 2, name, length + 1) != 0)
                    continue;
                hint = index;
            }
            std::uint32_t have[5] = {};   /* +0x24 : breed, hoog, diep, lagen, ligging */
            std::uint32_t kind = 0, bytes = 0;
            const auto pixels = Follow(Follow(info + 0x70));
            if (!Get(info + 0x1c, kind) || !Get(info + 0x50, bytes) || !coop::game::CanReadMemory(info + 0x24, sizeof(have)) || pixels == 0)
                return 0;
            std::memcpy(have, reinterpret_cast<const void*>(info + 0x24), sizeof(have));
            if (kind != format || have[0] != width || have[1] != height || have[2] != 1 || have[3] != 1 || (have[4] & 7) != blockBits || bytes < size)
                return 0;
            return coop::game::CanReadMemory(pixels, size) ? pixels : 0;
        }
        return 0;
    }

}
