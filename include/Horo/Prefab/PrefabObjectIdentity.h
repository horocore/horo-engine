#pragma once

/**
 * @file PrefabObjectIdentity.h
 * @brief Stable prefab asset, occurrence and object identities.
 */

#include "Horo/Assets/AssetId.h"
#include "Horo/Foundation/StrongId.h"
#include "Horo/Prefab/PrefabErrors.h"
#include "Horo/Prefab/PrefabHardLimits.h"

#include <array>
#include <compare>
#include <cstddef>
#include <cstdint>
#include <span>
#include <utility>

namespace Horo::Prefab {
    /** @brief Maximum nested placement segments in one persisted object address. */
    inline constexpr std::size_t MaximumPrefabObjectScopeDepth = PrefabHardLimits::NestedPrefabDepth;

    struct PrefabInstanceIdTag;

    /** @brief Stable identity of one authored prefab occurrence in a containing document. */
    using PrefabInstanceId = Foundation::Detail::NonZeroId64<PrefabInstanceIdTag, PrefabErrors::IdentityInvalid>;

    /** @brief Persisted local slot identifying one authored prefab object; zero is the root slot. */
    struct LocalObjectId final {
        std::uint32_t value{};

        /** @brief Reports whether this slot identifies the root. @return True only for slot zero. */
        [[nodiscard]] constexpr bool IsRoot() const noexcept {
            return value == 0;
        }

        [[nodiscard]] constexpr auto operator<=>(const LocalObjectId &) const noexcept = default;
    };

    /** @brief Path-independent reference to one prefab asset. */
    class PrefabAssetReference final {
    public:
        /** @brief Constructs an invalid empty reference. */
        PrefabAssetReference() = default;

        /**
         * @brief Validates an Asset Registry identity for prefab use.
         * @param assetId Stable sidecar-owned asset identity.
         * @return Reference or PrefabErrors::ReferenceInvalid.
         */
        [[nodiscard]] static Result<PrefabAssetReference> Create(const Assets::AssetId &assetId);

        /** @brief Returns the authoritative asset identity. @return Stable path-independent identity. */
        [[nodiscard]] const Assets::AssetId &Asset() const noexcept;
        /** @brief Reports whether this reference contains a valid AssetId. @return True for a usable reference. */
        [[nodiscard]] bool IsValid() const noexcept;

        [[nodiscard]] auto operator<=>(const PrefabAssetReference &) const noexcept = default;

    private:
        explicit PrefabAssetReference(Assets::AssetId assetId) noexcept : assetId_(std::move(assetId)) {}

        Assets::AssetId assetId_{};
    };

    /** @brief Stable address of an object inside a possibly nested prefab occurrence. */
    class PrefabObjectAddress final {
    public:
        /** @brief Constructs the root object in the outer source scope. */
        PrefabObjectAddress() = default;

        /**
         * @brief Copies and validates a bounded nested placement scope.
         * @param nestedInstanceScope Outer-to-inner non-root placement slots.
         * @param sourceObject Target local object in the final scope; zero denotes its root.
         * @return Stable address or PrefabErrors::AddressInvalid.
         */
        [[nodiscard]] static Result<PrefabObjectAddress> Create(std::span<const LocalObjectId> nestedInstanceScope,
                                                                LocalObjectId sourceObject);

        /** @brief Returns the immutable outer-to-inner placement scope. @return Borrowed bounded scope. */
        [[nodiscard]] std::span<const LocalObjectId> NestedInstanceScope() const noexcept;

        /** @brief Returns the target object in the final source scope. @return Stable local slot. */
        [[nodiscard]] constexpr LocalObjectId SourceObject() const noexcept {
            return sourceObject_;
        }

        [[nodiscard]] constexpr auto operator<=>(const PrefabObjectAddress &) const noexcept = default;

    private:
        PrefabObjectAddress(std::array<LocalObjectId, MaximumPrefabObjectScopeDepth> scope, std::uint8_t scopeSize,
                            LocalObjectId sourceObject) noexcept
            : scope_(scope), scopeSize_(scopeSize), sourceObject_(sourceObject) {}

        std::array<LocalObjectId, MaximumPrefabObjectScopeDepth> scope_{};
        std::uint8_t scopeSize_{};
        LocalObjectId sourceObject_{};
    };

    /** @brief Collision-free logical key for one expanded object before scene-ID hashing. */
    struct ExpandedPrefabObjectKey final {
        PrefabInstanceId instance;  /**< Stable containing scene-instance identity. */
        PrefabObjectAddress object; /**< Exact nested prefab-local target. */

        /** @brief Reports whether both identity dimensions are usable. @return True for a valid logical expansion key. */
        [[nodiscard]] constexpr bool IsValid() const noexcept {
            return instance.IsValid();
        }

        [[nodiscard]] constexpr auto operator<=>(const ExpandedPrefabObjectKey &) const noexcept = default;
    };

}  // namespace Horo::Prefab
