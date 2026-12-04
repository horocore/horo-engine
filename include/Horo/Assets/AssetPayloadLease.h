#pragma once

/** @file AssetPayloadLease.h @brief Immutable cooked payload pin and its byte and digest access. */

#include "Horo/Foundation/Sha256.h"

#include <cstddef>
#include <memory>
#include <span>

namespace Horo::Assets {
    namespace Detail {
        struct AssetPayloadAllocation;
    }

    /** @brief Copyable immutable allocation pin; safe to retain after eviction or cache destruction. */
    class AssetPayloadLease final {
    public:
        /** @brief Construct an empty pin. */
        AssetPayloadLease() noexcept = default;
        /** @brief Read retained bytes. @return Empty for an empty lease; otherwise a borrow bounded by this lease. */
        [[nodiscard]] std::span<const std::byte> Bytes() const noexcept;
        /** @brief Read canonical content identity. @return Zero for an empty lease. */
        [[nodiscard]] Sha256Digest Digest() const noexcept;
        /** @brief Compare actual allocation ownership. @param other Other pin. @return True for the same allocation. */
        [[nodiscard]] bool SharesAllocationWith(const AssetPayloadLease &other) const noexcept;

    private:
        friend class AssetPayloadCache;
        explicit AssetPayloadLease(std::shared_ptr<const Detail::AssetPayloadAllocation> allocation) noexcept;
        std::shared_ptr<const Detail::AssetPayloadAllocation> allocation_;
    };
}  // namespace Horo::Assets
