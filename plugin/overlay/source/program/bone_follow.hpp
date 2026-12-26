#pragma once

#include <cstdint>
#include <cstring>

/*
 * Kledingstuk volgt de botten van het lijf, zoals het spel het bij Link zelf doet (main+0x118f6c0, BOTW 1.9.0 ; offsets uit die
 * functie) : plek en schaal van de acteur overnemen, en daarna van elke bot met dezelfde naam de stand t.o.v. zijn ouder. Alleen
 * geheugen en functies van het model zelf, dus ook buiten het spel te testen (tools/test_gear_swap.py).
 */
namespace coop::bone_follow {

    constexpr int MaxPairs = 160;     /* gemeten : lijf 121 botten, kledingstuk hoogstens 100 (tools/test_gear_bones.py) */
    constexpr int MaxUnits = 4;

    constexpr std::uintptr_t Actor_Id = 0x60, Actor_State = 0x64, Actor_Mtx = 0x398, Actor_Scale = 0x418, Actor_Models = 0x4e0;
    constexpr std::uintptr_t Models_Count = 0x38, Models_List = 0x40, Models_Mtx = 0x58, Models_Scale = 0x88, Models_Flags = 0xa0;
    constexpr std::uint8_t Models_Moved = 1;    /* alles opnieuw doorrekenen */
    enum UnitFn { BoneCount = 0x30, FindBone = 0x38, BoneName = 0x40, SetLocal = 0x48, GetLocal = 0x60, GetWorld = 0x70 };

    template <typename T>
    T Read(std::uintptr_t at) {
        T value;
        std::memcpy(&value, reinterpret_cast<const void*>(at), sizeof(T));
        return value;
    }
    template <typename Fn>
    Fn Method(std::uintptr_t unit, UnitFn slot) { return reinterpret_cast<Fn>(Read<std::uintptr_t>(Read<std::uintptr_t>(unit) + slot)); }

    /* sead::SafeString. De destructor zorgt dat het spel hem via x8 teruggeeft, zoals BoneName doet. */
    struct Name {
        std::uintptr_t m_Vtable = 0;
        const char* m_Str = nullptr;
        Name() = default;
        ~Name() {}
    };

    inline int Units(std::uintptr_t models, std::uintptr_t out[MaxUnits]) {
        const int n = Read<int>(models + Models_Count);
        const auto list = Read<std::uintptr_t>(models + Models_List);
        int found = 0;
        for (int i = 0; i < n && found < MaxUnits; i++)
            out[found++] = Read<std::uintptr_t>(Read<std::uintptr_t>(list + 8ull * static_cast<unsigned>(i)));
        return found;
    }

    /* Welke bot van het stuk bij welke bot van het lijf hoort. */
    struct Map {
        struct Pair {
            std::uintptr_t m_From, m_To;
            int m_FromBone, m_ToBone;
        };
        std::uintptr_t m_Body = 0, m_Piece = 0;                 /* acteurs */
        std::uint32_t  m_BodyId = 0, m_PieceId = 0;
        std::uintptr_t m_BodyModels = 0, m_PieceModels = 0;
        int            m_Count = 0, m_Own = 0;                  /* gekoppeld ; botten die alleen het stuk heeft */
        Pair           m_Pairs[MaxPairs];

        static bool Is(std::uintptr_t actor, std::uint32_t id, std::uintptr_t models) {
            return actor != 0 && Read<std::uint32_t>(actor + Actor_Id) == id && Read<std::uint8_t>(actor + Actor_State) == 1
                && Read<std::uintptr_t>(actor + Actor_Models) == models;
        }
        bool Valid() const { return m_Count != 0 && Is(m_Body, m_BodyId, m_BodyModels) && Is(m_Piece, m_PieceId, m_PieceModels); }
        bool For(std::uintptr_t body, std::uintptr_t piece) const { return m_Body == body && m_Piece == piece && Valid(); }

        /* Beide met modellen (game::ModelsOf). */
        bool Build(std::uintptr_t body, std::uintptr_t piece) {
            m_Body = body;
            m_Piece = piece;
            m_BodyId = Read<std::uint32_t>(body + Actor_Id);
            m_PieceId = Read<std::uint32_t>(piece + Actor_Id);
            m_BodyModels = Read<std::uintptr_t>(body + Actor_Models);
            m_PieceModels = Read<std::uintptr_t>(piece + Actor_Models);
            m_Count = m_Own = 0;
            std::uintptr_t from[MaxUnits], to[MaxUnits];
            const int nFrom = Units(m_BodyModels, from), nTo = Units(m_PieceModels, to);
            for (int u = 0; u < nTo; u++) {
                const int bones = Method<int (*)(std::uintptr_t)>(to[u], BoneCount)(to[u]);
                for (int bone = 0; bone < bones; bone++) {
                    const Name name = Method<Name (*)(std::uintptr_t, int)>(to[u], BoneName)(to[u], bone);
                    int at = -1, unit = 0;
                    for (; unit < nFrom; unit++)
                        if ((at = Method<int (*)(std::uintptr_t, const Name*)>(from[unit], FindBone)(from[unit], &name)) >= 0)
                            break;
                    if (at < 0) {
                        m_Own++;
                        continue;
                    }
                    if (m_Count == MaxPairs)
                        return false;
                    m_Pairs[m_Count++] = { from[unit], to[u], at, bone };
                }
            }
            return m_Count != 0;
        }

        /* Alleen als Valid(). Het model van het stuk moet daarna nog doorgerekend worden. place : ook de plek van het lijf. */
        void Copy(bool place) const {
            if (place) {
                std::memcpy(reinterpret_cast<void*>(m_Piece + Actor_Mtx), reinterpret_cast<const void*>(m_Body + Actor_Mtx), 48);
                std::memcpy(reinterpret_cast<void*>(m_PieceModels + Models_Mtx), reinterpret_cast<const void*>(m_Body + Actor_Mtx), 48);
            }
            std::memcpy(reinterpret_cast<void*>(m_Piece + Actor_Scale), reinterpret_cast<const void*>(m_Body + Actor_Scale), 12);
            std::memcpy(reinterpret_cast<void*>(m_PieceModels + Models_Scale), reinterpret_cast<const void*>(m_BodyModels + Models_Scale), 12);
            *reinterpret_cast<std::uint8_t*>(m_PieceModels + Models_Flags) |= Models_Moved;
            for (int i = 0; i < m_Count; i++) {
                const Pair& p = m_Pairs[i];
                alignas(16) float mtx[12];
                alignas(16) float scale[4];
                Method<void (*)(std::uintptr_t, float*, float*, int)>(p.m_From, GetLocal)(p.m_From, mtx, scale, p.m_FromBone);
                Method<void (*)(std::uintptr_t, const float*, const float*, int)>(p.m_To, SetLocal)(p.m_To, mtx, scale, p.m_ToBone);
            }
        }

        struct Place {
            char  m_Bone[32] = "";
            float m_Piece[3] = {}, m_Body[3] = {};      /* in de wereld */
        };
        /* Alleen als Valid(). Staan drie gekoppelde botten (eerste, middelste, laatste) van het doorgerekende stuk bij die van het lijf,
           en zijn ze niet tot niets gekrompen ? out : de bot die niet klopt, anders de laatste. */
        bool Fits(float limit, Place& out) const {
            const int picks[] = { 0, m_Count / 2, m_Count - 1 };
            for (const int i : picks) {
                const Pair& p = m_Pairs[i];
                alignas(16) float piece[12], body[12];
                Method<void (*)(std::uintptr_t, float*, int)>(p.m_To, GetWorld)(p.m_To, piece, p.m_ToBone);
                Method<void (*)(std::uintptr_t, float*, int)>(p.m_From, GetWorld)(p.m_From, body, p.m_FromBone);
                const Name name = Method<Name (*)(std::uintptr_t, int)>(p.m_To, BoneName)(p.m_To, p.m_ToBone);
                std::strncpy(out.m_Bone, name.m_Str != nullptr ? name.m_Str : "?", sizeof(out.m_Bone) - 1);
                float apart = 0.0f, sizePiece = 0.0f, sizeBody = 0.0f;
                for (int r = 0; r < 3; r++) {
                    out.m_Piece[r] = piece[r * 4 + 3];
                    out.m_Body[r] = body[r * 4 + 3];
                    const float d = piece[r * 4 + 3] - body[r * 4 + 3];
                    apart += d * d;
                    sizePiece += piece[r * 4] * piece[r * 4];
                    sizeBody += body[r * 4] * body[r * 4];
                }
                if (!(apart <= limit * limit) || !(sizePiece >= sizeBody * 0.01f)) /* ook NaN */
                    return false;
            }
            return true;
        }
    };

}
