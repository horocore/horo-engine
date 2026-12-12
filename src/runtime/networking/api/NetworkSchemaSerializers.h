#pragma once

/**
 * @file NetworkSchemaSerializers.h
 * @brief Serializer section of the canonical network schema.
 */

#include "Horo/Network/RpcDescriptorRegistry.h"

namespace Horo::Network::Detail {
    /**
     * @brief Fingerprints the exact union of field and RPC serializer metadata without invoking adapters.
     * @param schemas Optional immutable replication declarations.
     * @param rpcs Optional immutable RPC declarations.
     * @param serializers One descriptor per distinct referenced owner, type and codec. No extras.
     * @return Canonical digest or a binding, validation or capacity error.
     */
    [[nodiscard]] Result<Sha256Digest> NetworkSchemaSerializerFingerprint(const ReplicationDescriptorSnapshotPtr &schemas,
                                                                          const RpcDescriptorSnapshotPtr &rpcs,
                                                                          std::span<const ReplicationSerializerDescriptor> serializers);
}  // namespace Horo::Network::Detail
