#pragma once
/** @file NetworkTargetTransport.h
 * @brief Shared project capability check for package admission and peer pairing.
 */
#include "Horo/Network/NetworkProjectSettings.h"

#include <algorithm>

namespace Horo::Network::Detail {
    /** @brief Match exact authored transport requirements, including optional unconfigured transport. */
    inline bool TransportMeetsProject(const TransportCapabilities &capabilities, const NetworkProjectSettings &project) {
        if (project.Transport().requirement == NetworkProjectTransportRequirement::Optional &&
            std::ranges::none_of(project.Transport().capabilities.requiredDelivery, [](const bool required) {
            return required;
        }))
            return ValidateTransportCapabilities(capabilities);
        return !ResolveTransportCapabilities(capabilities, capabilities.revision, project.Transport().capabilities).HasError();
    }

}  // namespace Horo::Network::Detail
