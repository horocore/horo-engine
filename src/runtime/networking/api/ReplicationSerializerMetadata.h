#pragma once

/**
 * @file ReplicationSerializerMetadata.h
 * @brief Shared validation and matching of inert serializer declarations.
 */

#include "Horo/Network/ReplicationSerializer.h"

#include <cmath>
#include <string_view>
#include <tuple>

namespace Horo::Network::SerializerMetadata {
    [[nodiscard]] constexpr bool IsOwnerSeparator(const unsigned char value) noexcept {
        return value == '.' || value == '-' || value == '_';
    }

    [[nodiscard]] constexpr bool IsLowercaseAlphanumeric(const unsigned char value) noexcept {
        return (value >= 'a' && value <= 'z') || (value >= '0' && value <= '9');
    }

    [[nodiscard]] inline bool IsCanonicalOwner(const std::string_view owner) noexcept {
        if (owner.empty())
            return false;
        bool previousSeparator = true;
        for (const unsigned char value : owner) {
            if (IsOwnerSeparator(value)) {
                if (previousSeparator)
                    return false;
                previousSeparator = true;
            } else {
                if (!IsLowercaseAlphanumeric(value))
                    return false;
                previousSeparator = false;
            }
        }
        return !previousSeparator;
    }

    [[nodiscard]] inline auto EntryKey(const ReplicationSerializerDescriptor &descriptor) noexcept {
        return std::tuple{std::string_view{descriptor.owner.value}, descriptor.valueType.Value(), descriptor.codec.Value()};
    }

    [[nodiscard]] inline bool ValidQuantization(const ReplicationSerializerDescriptor &descriptor) noexcept {
        using enum ReplicationQuantizationMode;
        if (descriptor.quantization.mode == Exact)
            return descriptor.quantization.step == 0.0;
        return descriptor.quantization.mode == NearestStep && descriptor.valueKind == ReplicationValueKind::FloatingPoint &&
               std::isfinite(descriptor.quantization.step) && descriptor.quantization.step > 0.0;
    }

    [[nodiscard]] inline bool ValidDescriptor(const ReplicationSerializerDescriptor &descriptor,
                                              const ReplicationSerializerRegistryLimits &limits) noexcept {
        return descriptor.valueType.IsValid() && descriptor.codec.IsValid() && IsCanonicalOwner(descriptor.owner.value) &&
               descriptor.valueKind < ReplicationValueKind::Count && ValidQuantization(descriptor) && descriptor.maximumEncodedBytes > 0 &&
               descriptor.maximumEncodedBytes <= limits.maximumEncodedBytes && descriptor.maximumElementCount > 0 &&
               descriptor.maximumElementCount <= limits.maximumElementCount;
    }

    [[nodiscard]] auto AdapterKey(const ModuleId &owner, const auto &field) {
        return std::tuple{std::string_view{owner.value}, field.valueType.Value(), field.codec.Value()};
    }

    [[nodiscard]] bool FieldFitsAdapter(const auto &field, const ReplicationSerializerDescriptor &adapter) noexcept {
        return field.limits.maximumEncodedBytes <= adapter.maximumEncodedBytes &&
               field.limits.maximumElementCount <= adapter.maximumElementCount;
    }

}  // namespace Horo::Network::SerializerMetadata
