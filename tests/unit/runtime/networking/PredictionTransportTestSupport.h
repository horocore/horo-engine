#pragma once

#include "Horo/Network/DeterministicTransport.h"
#include "Horo/Network/NetworkInputHistory.h"

namespace Horo::Network::InputTest {
    /** @brief Two channels on one simulated link carry commands and receipts in opposite directions. */
    inline DeterministicTransport LinkWithLoss(std::size_t slots = 1) {
        return DeterministicTransport::Create({.mode = DeterministicTransportMode::Simulated,
                                               .maximumScheduledDeliveries = 8,
                                               .maximumPayloadBytes = MaximumNetworkInputPacketBytes,
                                               .maximumChannels = 2,
                                               .budgetCapacity = {slots, 8, 4096},
                                               .budgetPolicy = {.revision = 1,
                                                                .maximumActiveConnections = slots,
                                                                .maximumQueuedMessages = 8,
                                                                .maximumQueuedBytes = 4096,
                                                                .maximumQueuedMessagesPerConnection = 8,
                                                                .maximumQueuedBytesPerConnection = 4096,
                                                                .maximumMessagesPerTick = 8,
                                                                .maximumBytesPerTick = 4096,
                                                                .maximumMessagesPerConnectionPerTick = 8,
                                                                .maximumBytesPerConnectionPerTick = 4096,
                                                                .saturationGraceTicks = 2},
                                               .scenario = {.revision = 1,
                                                            .seed = 137,
                                                            .latencyTicks = 3,
                                                            .jitterTicks = 1,
                                                            .lossPerTenThousand = 10000,
                                                            .maximumFragmentBytes = MaximumNetworkInputPacketBytes}})
            .Value();
    }

}  // namespace Horo::Network::InputTest
