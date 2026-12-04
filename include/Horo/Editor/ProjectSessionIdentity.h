#pragma once

/** @file ProjectSessionIdentity.h @brief Identity of an unpublished editor project session. */

#include <cstdint>

namespace Horo::Editor {
    /** @brief Generation-safe identity of one unpublished project session candidate. */
    struct ProjectSessionCandidateId {
        std::uint64_t value{};
        [[nodiscard]] bool operator==(const ProjectSessionCandidateId &) const noexcept = default;
    };
}  // namespace Horo::Editor
