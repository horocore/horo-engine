#pragma once

/**
 * @file NetworkPreviewPreferences.h
 * @brief Values and limits for local network preview.
 */

#include <compare>
#include <cstdint>

namespace Horo::Network {
    /**
     * @brief User-only local preview controls; these values are never project or packaged runtime authority.
     *
     * This type intentionally does not appear in NetworkProjectSettingsInput. A preview adapter may use it
     * to resolve a local editor session, but it cannot change a project profile, release artifact, or server
     * configuration.
     */
    struct NetworkPreviewPreferences final {
        static constexpr std::uint32_t MinimumPreviewClients = 1;
        static constexpr std::uint32_t MaximumPreviewClients = 16;
        static constexpr std::uint32_t MaximumSimulatedLatencyMilliseconds = 500;

        std::uint32_t maxPreviewClients{4};           /**< Concurrent local preview clients. */
        std::uint32_t simulatedLatencyMilliseconds{}; /**< Artificial one-way loopback delay. */

        /** @brief Checks the bounded user-preview representation. @return True when all values are admissible. */
        [[nodiscard]] constexpr bool IsValid() const noexcept {
            return maxPreviewClients >= MinimumPreviewClients && maxPreviewClients <= MaximumPreviewClients &&
                   simulatedLatencyMilliseconds <= MaximumSimulatedLatencyMilliseconds;
        }

        constexpr auto operator<=>(const NetworkPreviewPreferences &) const noexcept = default;
    };
}  // namespace Horo::Network
