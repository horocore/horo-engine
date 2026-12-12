#include "NetworkSchemaSerializers.h"

#include "Horo/Network/NetworkErrors.h"
#include "ReplicationSerializerMetadata.h"

#include <algorithm>
#include <array>
#include <bit>
#include <cstdint>
#include <new>
#include <string_view>
#include <vector>

namespace Horo::Network::Detail {
    namespace {
        /** @brief Tracks binding coverage without copying owned metadata. */
        struct Entry final {
            const ReplicationSerializerDescriptor *descriptor;
            bool referenced{};
        };

        /** @brief Uses the runtime registry ordering for sorting and matching. */
        [[nodiscard]] auto Key(const Entry &entry) noexcept {
            return SerializerMetadata::EntryKey(*entry.descriptor);
        }

        /** @brief Marks a matching, sufficiently large adapter and returns null on success. */
        [[nodiscard]] const ErrorCodeDescriptor *Bind(std::span<Entry> entries, const ModuleId &owner, const auto &field) {
            const auto key = SerializerMetadata::AdapterKey(owner, field);
            const auto found = std::ranges::lower_bound(entries, key, {}, Key);
            if (found == entries.end() || Key(*found) != key)
                return &NetworkErrors::ReplicationSerializerUnknown;
            if (!SerializerMetadata::FieldFitsAdapter(field, *found->descriptor))
                return &NetworkErrors::ReplicationSerializerCapacityExceeded;
            found->referenced = true;
            return nullptr;
        }

        /** @brief Appends one big-endian word. Count and owner bounds keep messages below the SHA-256 length limit. */
        void Word(Sha256Builder &hash, std::uint64_t value) noexcept {
            std::array<std::byte, 8> bytes{};
            for (auto &byte : bytes) {
                byte = static_cast<std::byte>(value >> 56U);
                value <<= 8U;
            }
            (void)hash.Update(bytes);
        }

        /** @brief Hashes sorted validated entries with explicit lengths and a single encoding for exact zero. */
        [[nodiscard]] Sha256Digest Digest(std::span<const Entry> entries) noexcept {
            Sha256Builder hash;
            constexpr std::string_view domain{"horo.network.schema-serializers.v1"};
            (void)hash.Update(std::as_bytes(std::span{domain}));
            Word(hash, entries.size());
            for (const auto &entry : entries) {
                const auto &descriptor = *entry.descriptor;
                Word(hash, descriptor.owner.value.size());
                (void)hash.Update(std::as_bytes(std::span{descriptor.owner.value}));
                Word(hash, descriptor.valueType.Value());
                Word(hash, descriptor.codec.Value());
                Word(hash, static_cast<std::uint64_t>(descriptor.valueKind));
                Word(hash, static_cast<std::uint64_t>(descriptor.quantization.mode));
                const double step = descriptor.quantization.step;
                Word(hash, std::bit_cast<std::uint64_t>(step == 0.0 ? 0.0 : step));
                Word(hash, descriptor.maximumEncodedBytes);
                Word(hash, descriptor.maximumElementCount);
            }
            return hash.Finalize();
        }

        /** @brief Preserves the original binding diagnostic without publishing a partial digest. */
        [[nodiscard]] Result<Sha256Digest> Fail(const ErrorCodeDescriptor &code) {
            return Result<Sha256Digest>::Failure(MakeError(code));
        }
    }  // namespace

    /** @copydoc NetworkSchemaSerializerFingerprint */
    Result<Sha256Digest> NetworkSchemaSerializerFingerprint(const ReplicationDescriptorSnapshotPtr &schemas,
                                                            const RpcDescriptorSnapshotPtr &rpcs,
                                                            std::span<const ReplicationSerializerDescriptor> serializers) {
        constexpr ReplicationSerializerRegistryLimits limits{};
        if (serializers.size() > limits.maximumSerializers)
            return Fail(NetworkErrors::ReplicationSerializerCapacityExceeded);

        std::vector<Entry> entries;
        try {
            entries.reserve(serializers.size());
        } catch (const std::bad_alloc &) {
            return Fail(NetworkErrors::ReplicationSerializerCapacityExceeded);
        }
        for (const auto &descriptor : serializers) {
            if (descriptor.owner.value.size() > RpcDescriptorLimits{}.maximumOwnerIdentityBytes)
                return Fail(NetworkErrors::ReplicationSerializerCapacityExceeded);
            if (!SerializerMetadata::ValidDescriptor(descriptor, limits))
                return Fail(NetworkErrors::ReplicationSerializerInvalid);
            entries.push_back({&descriptor});
        }
        std::ranges::sort(entries, {}, Key);
        if (std::ranges::adjacent_find(entries, {}, Key) != entries.end())
            return Fail(NetworkErrors::ReplicationSerializerConflict);

        if (schemas) {
            for (const auto &schema : schemas->Schemas())
                for (const auto &field : schema.fields)
                    if (const auto *error = Bind(entries, schema.owner, field))
                        return Fail(*error);
        }
        if (rpcs) {
            for (const auto &rpc : rpcs->Descriptors())
                for (const auto &parameter : rpc.parameters)
                    if (Bind(entries, rpc.owner, parameter))
                        return Fail(NetworkErrors::RpcParameterUnsupported);
        }
        if (!std::ranges::all_of(entries, &Entry::referenced))
            return Fail(NetworkErrors::ReplicationSerializerInvalid);
        return Result<Sha256Digest>::Success(Digest(entries));
    }
}  // namespace Horo::Network::Detail
