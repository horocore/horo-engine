#pragma once

/** @file
 * @brief Build-only disclosure contract for the configured reference model endpoint.
 */

#include <string_view>

namespace Horo::Agent {
    /**
     * @brief Identifies a configured address that is safe to disclose in a local Ollama review.
     * @param endpoint The configured service address, including any base path.
     * @return True for an admitted loopback address without userinfo, query or fragment.
     */
    [[nodiscard]] bool IsReviewableOllamaEndpoint(std::string_view endpoint);
}  // namespace Horo::Agent
