/*
 * Verrou des conversions de nombres de la libc (newlib de devkitA64).
 *
 * Sans libnx, __getreent renvoie la meme structure _reent a tous les fils (verifie dans l'ELF :
 * __getreent charge toujours _impure_ptr). Les conversions de flottants de snprintf (%f, _dtoa_r) et
 * de sscanf (%f, _strtod_r) puisent dans les Bigint de cette structure (_Balloc, _Bfree) sans verrou.
 * Le fil reseau (net_probe : MTX, EMTX, WPN... a chaque image) et le fil du jeu (journal Logging.Log)
 * convertissent des flottants en meme temps : la liste libre des Bigint se corrompt.
 *
 * Constat (essai ganon13, J1, 2026-12-08) : a partir de 12:28:52, les chiffres des conversions sont
 * ecrits a 0x1000000 (« Unmapped Write8 @ 0x1000000 = 0x31 »), les nombres disparaissent du journal
 * (« pos=(-   .  , ...) »), 921 911 acces non mappes remplissent le journal d'Eden, puis le jeu se fige
 * (0 image/s) a 12:38.
 *
 * Correctif : l'edition de liens remplace les appels a snprintf, vsnprintf, sscanf et vsscanf du module
 * par les fonctions ci-dessous (-Wl,--wrap, plugin/build.sh), qui prennent un verrou commun. Le verrou
 * est recursif par fil (registre TPIDRRO_EL0) et cede le processeur apres quelques tours : un fil de
 * priorite haute ne bloque pas indefiniment le fil qui le tient.
 */
#include <atomic>
#include <cstdarg>
#include <cstddef>
#include <cstdint>

extern "C" {
    void svcSleepThread(std::int64_t nano);
    int __real_vsnprintf(char* buffer, std::size_t size, const char* format, std::va_list args);
    int __real_vsscanf(const char* input, const char* format, std::va_list args);
}

namespace {
    std::atomic<std::uintptr_t> s_Owner { 0 };
    unsigned s_Depth = 0;

    std::uintptr_t ThreadId() {
        std::uintptr_t value;
        asm volatile("mrs %0, tpidrro_el0" : "=r"(value));
        return value;
    }

    class Guard {
    public:
        Guard() : m_Self(ThreadId()) {
            if (s_Owner.load(std::memory_order_acquire) == m_Self) {
                ++s_Depth;
                return;
            }
            for (unsigned spins = 0;; ++spins) {
                std::uintptr_t expected = 0;
                if (s_Owner.compare_exchange_weak(expected, m_Self, std::memory_order_acquire, std::memory_order_relaxed))
                    break;
                if (spins >= 64)
                    svcSleepThread(100000);  /* 0,1 ms : laisse tourner le fil qui tient le verrou */
            }
            s_Depth = 1;
        }

        ~Guard() {
            if (--s_Depth == 0)
                s_Owner.store(0, std::memory_order_release);
        }

        Guard(const Guard&) = delete;
        Guard& operator=(const Guard&) = delete;

    private:
        std::uintptr_t m_Self;
    };
}

extern "C" {
    int __wrap_vsnprintf(char* buffer, std::size_t size, const char* format, std::va_list args) {
        Guard guard;
        return __real_vsnprintf(buffer, size, format, args);
    }

    int __wrap_snprintf(char* buffer, std::size_t size, const char* format, ...) {
        std::va_list args;
        va_start(args, format);
        int result;
        {
            Guard guard;
            result = __real_vsnprintf(buffer, size, format, args);
        }
        va_end(args);
        return result;
    }

    int __wrap_vsscanf(const char* input, const char* format, std::va_list args) {
        Guard guard;
        return __real_vsscanf(input, format, args);
    }

    int __wrap_sscanf(const char* input, const char* format, ...) {
        std::va_list args;
        va_start(args, format);
        int result;
        {
            Guard guard;
            result = __real_vsscanf(input, format, args);
        }
        va_end(args);
        return result;
    }
}
