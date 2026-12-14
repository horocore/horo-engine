#pragma once

/** @file AssetRegistryReadSnapshot.h @brief Immutable asset registry pin and read declarations. */

#include "Horo/Assets/AssetId.h"
#include "Horo/Assets/AssetRegistryRevision.h"

#include <memory>
#include <span>
#include <string_view>
#include <utility>

namespace Horo::Assets {
    struct AssetRecord;

    class AssetRegistry;

    /** @brief Thread-safe immutable registry snapshot pinned independently from later replacements.
     * @details Include AssetRegistrySnapshot.h when consuming borrowed asset records.
     */
    class AssetRegistrySnapshot final {
    public:
        AssetRegistrySnapshot() = default;
        /** @brief Returns the revision pinned by this snapshot. @return Zero for an empty snapshot. */
        [[nodiscard]] AssetRegistryRevision Revision() const noexcept;

        /** @brief Tests exact publication identity. Revision numbers can coincide across independent registries.
         * @param other Another pinned registry snapshot.
         * @return True only when both pins reference the same immutable state.
         */
        [[nodiscard]] bool SharesPublication(const AssetRegistrySnapshot &other) const noexcept {
            return state_ && state_ == other.state_;
        }

        /** @brief Returns all records in deterministic AssetId order. @return Borrowed records pinned by this snapshot. */
        [[nodiscard]] std::span<const AssetRecord> Records() const noexcept;
        /** @brief Finds a record by stable identity without allocation. @param id Identity to resolve. @return Borrowed
         * record or null when absent. */
        [[nodiscard]] const AssetRecord *Find(AssetId id) const noexcept;
        /** @brief Finds a record by normalized project path without allocation. @param normalizedProjectPath Canonical
         * forward-slash ProjectPath text. @return Borrowed record or null when absent. */
        [[nodiscard]] const AssetRecord *FindByPath(std::string_view normalizedProjectPath) const noexcept;

    private:
        struct State;
        friend class AssetRegistry;

        explicit AssetRegistrySnapshot(std::shared_ptr<const State> state) noexcept : state_(std::move(state)) {}

        std::shared_ptr<const State> state_;
    };
}  // namespace Horo::Assets
