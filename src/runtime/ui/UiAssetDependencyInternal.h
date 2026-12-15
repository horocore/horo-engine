#pragma once

/**
 * @file UiAssetDependencyInternal.h
 * @brief Target-private dependency merge and localized asset selection for Runtime UI models.
 */

#include "Horo/Runtime/Ui/UiAssetDependency.h"
#include "Horo/Runtime/Ui/UiErrors.h"
#include "Horo/Runtime/Ui/UiLocalization.h"

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <limits>
#include <optional>
#include <span>
#include <utility>
#include <vector>

namespace Horo::Runtime::Ui::Internal {
    /** @brief Applies the declared fallback policy to an already validated locale chain and available asset set. */
    template <typename Available>
    [[nodiscard]] Result<std::optional<UiLocalizedAssetSelection>> SelectLocalizedAsset(const UiLocalizedAssetReference &reference,
                                                                                        const std::span<const UiLocaleTag> chain,
                                                                                        Available available) {
        using Selection = Result<std::optional<UiLocalizedAssetSelection>>;
        const auto variants = reference.Variants();
        for (const UiLocaleTag &locale : chain) {
            const auto found = std::ranges::lower_bound(variants, locale, {}, &UiLocalizedAssetVariant::locale);
            if (found != variants.end() && found->locale == locale && available(found->asset))
                return Selection::Success(UiLocalizedAssetSelection{found->asset, found->locale.Value(), false});
        }
        using enum UiLocalizedAssetFallbackPolicy;
        const auto neutral = reference.NeutralAsset();
        if (reference.FallbackPolicy() == UseNeutral && neutral && available(*neutral))
            return Selection::Success(UiLocalizedAssetSelection{*neutral, {}, true});
        if (reference.FallbackPolicy() == Omit)
            return Selection::Success(std::nullopt);
        return Selection::Failure(MakeError(UiErrors::LocalizedAssetUnavailable));
    }

    /** @brief Result of merging one validated-or-unvalidated dependency into an ordered manifest. */
    enum class UiAssetDependencyMergeResult : std::uint8_t {
        Inserted,
        Strengthened,
        Invalid,
        Conflict,
        CapacityExceeded,
    };

    /**
     * @brief Merges a dependency by stable asset identity while preserving canonical order.
     * @param dependencies Ordered manifest to update.
     * @param dependency Candidate dependency; invalid data is reported without mutation.
     * @param maximumSize Maximum manifest size for newly inserted identities.
     * @return Merge outcome; conflicting type and capacity failures leave the manifest unchanged.
     */
    [[nodiscard]] inline UiAssetDependencyMergeResult MergeUiAssetDependency(
        std::vector<UiAssetDependency> &dependencies, UiAssetDependency dependency,
        const std::size_t maximumSize = std::numeric_limits<std::size_t>::max()) {
        using enum UiAssetDependencyMergeResult;
        if (!dependency.asset.IsValid() || dependency.expectedType.Value().empty())
            return Invalid;

        const auto position = std::ranges::lower_bound(dependencies, dependency.asset, {}, &UiAssetDependency::asset);
        if (position != dependencies.end() && position->asset == dependency.asset) {
            if (position->expectedType != dependency.expectedType)
                return Conflict;
            position->required = position->required || dependency.required;
            return Strengthened;
        }
        if (dependencies.size() >= maximumSize)
            return CapacityExceeded;
        dependencies.insert(position, std::move(dependency));
        return Inserted;
    }
}  // namespace Horo::Runtime::Ui::Internal
