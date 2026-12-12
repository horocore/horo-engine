#pragma once

#include "Horo/Network/NetworkInputHistory.h"
#include "NetworkTestUtils.h"

namespace Horo::Network::InputTest {
    using TestSupport::Id;

    /** @brief Two different local connections sharing a server-issued input grant. */
    inline NetworkInputGrant Grant(const ReplicationExecutionRole role, const Input::SimulationTick first = 41) {
        const bool client = role == ReplicationExecutionRole::AutonomousClient;
        const auto player = Id<NetworkPeerId>(3);
        ReplicationRoleBinding binding{Id<ReplicationRoleRevision>(5),
                                       Id<NetworkSessionGeneration>(7),
                                       NetworkObjectId::Create(Id<ReplicationAuthorityEpoch>(11), 9, 2).Value(),
                                       Id<ReplicationSchemaId>(15),
                                       {1, 0},
                                       role,
                                       client ? std::optional{player} : std::nullopt,
                                       player};
        return {binding,
                TestSupport::Connection(client ? 1 : 7),
                TestSupport::Session(client ? 6 : 8),
                client ? Id<NetworkPeerId>(13) : player,
                Id<NetworkInputStreamId>(17),
                TestSupport::WireIdentity<MessageSchemaId>(19),
                first};
    }

    /** @brief Captured edges and signed axes retained even when a batch is retransmitted. */
    inline Input::GameplayInputFrame Frame(const Input::SimulationTick tick) {
        return {tick, 0.25F, -0.5F, 2.0F, -1.5F, true, false, true, true, false};
    }

}  // namespace Horo::Network::InputTest
