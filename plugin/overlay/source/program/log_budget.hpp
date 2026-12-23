#pragma once

#include "clock.hpp"

/*
 * Logregels begrenzen zonder ze na een tijd helemaal kwijt te zijn : een vast aantal voor de hele sessie was na een kwartier
 * op, en dan bleef een latere fout onzichtbaar. Hier begint het tellen elke tien minuten opnieuw. Een draad per teller.
 */
namespace coop::log_budget {

    class Budget {
    public:
        constexpr explicit Budget(int lines) : m_Lines(lines) { }

        bool Allow() {
            if (m_Used < m_Lines) {
                if (m_Used++ == 0)
                    m_SinceMs = coop::clock::NowMs();
                return true;
            }
            if (coop::clock::NowMs() - m_SinceMs < WindowMs)
                return false;
            m_SinceMs = coop::clock::NowMs();
            m_Used = 1;
            return true;
        }

    private:
        static constexpr std::uint64_t WindowMs = 600000;
        int m_Lines;
        int m_Used = 0;
        std::uint64_t m_SinceMs = 0;
    };

}
