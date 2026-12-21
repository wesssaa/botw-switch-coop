#pragma once

#include <cstdint>

namespace coop::session {
    struct SpatialScope {
        std::uint64_t m_StageRevision = 0;
        std::uint64_t m_PeerTrack = 0;

        constexpr bool Matches(const SpatialScope& current) const {
            return m_PeerTrack != 0 && m_StageRevision == current.m_StageRevision
                && m_PeerTrack == current.m_PeerTrack;
        }
    };

}
