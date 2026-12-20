#pragma once

/** @file UiCanvasPreviewTypes.h
 * @brief Canvas preview controls and evaluated geometry that can be copied into a presentation.
 */

#include "Horo/Runtime/Ui/UiCanvasSpace.h"
#include "Horo/Runtime/Ui/UiLayout.h"
#include "Horo/Runtime/Ui/UiLocalization.h"
#include "Horo/Runtime/Ui/UiPaintSnapshot.h"
#include "Horo/Runtime/Ui/UiPresentationProfiles.h"

#include <array>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <optional>
#include <vector>

namespace Horo::Editor {
    enum class UiCanvasPreviewDevice : std::uint8_t {
        Desktop,
        Phone,
        Tablet,
        Count
    };
    enum class UiCanvasLayoutTool : std::uint8_t {
        Select,
        Move,
        Resize,
        Anchors,
        Count
    };

    /** @brief Workspace values only; none enters a source document or undo history. */
    struct UiCanvasPreviewState final {
        UiCanvasPreviewDevice device{UiCanvasPreviewDevice::Desktop};
        bool rotated{};
        std::uint32_t zoomPercent{100};
        Runtime::Ui::UiLogicalPoint pan;
        Runtime::Ui::UiScalar grid{8 * 64};
        bool snap{true};
        UiCanvasLayoutTool tool{UiCanvasLayoutTool::Select};
        std::array<Runtime::Ui::UiScalar, 8> horizontalGuides{};
        std::array<Runtime::Ui::UiScalar, 8> verticalGuides{};
        std::uint8_t horizontalGuideCount{};
        std::uint8_t verticalGuideCount{};

        std::optional<Runtime::Ui::UiPresentationCapabilities> inputCapabilities; /**< Absent uses the virtual device preset. */

        static constexpr int MinimumScalePercent = 50;
        static constexpr int MaximumScalePercent = 300;
        int userScalePercent{100}; /**< Virtual Runtime UI user scale, independent of editor zoom. */

        /** @brief Optional immutable simulation supplied by the session, independent of the editor display language. */
        std::shared_ptr<const Runtime::Ui::UiLocaleFallbackChain> assetLocales;
        bool highContrast{}; /**< Requests the shared accessibility style layer for this virtual viewport. */

        /** @brief Resolves the virtual input devices independently of the physical editor host.
         * @return Explicit capability set (including None), or the selected preview preset.
         */
        [[nodiscard]] Runtime::Ui::UiPresentationCapabilities AvailableInput() const noexcept {
            using Capabilities = Runtime::Ui::UiPresentationCapabilities;
            constexpr auto desktop =
                static_cast<Capabilities>(static_cast<unsigned>(Capabilities::Keyboard) | static_cast<unsigned>(Capabilities::Pointer));
            return inputCapabilities.value_or(device == UiCanvasPreviewDevice::Desktop ? desktop : Capabilities::Touch);
        }

        /** @brief Checks device, tool and bounded viewport controls. @return Whether preview input is valid. */
        [[nodiscard]] bool IsValid() const noexcept {
            return device < UiCanvasPreviewDevice::Count && tool < UiCanvasLayoutTool::Count && zoomPercent >= 10 && zoomPercent <= 800 &&
                   userScalePercent >= MinimumScalePercent && userScalePercent <= MaximumScalePercent && grid > 0 &&
                   horizontalGuideCount <= horizontalGuides.size() && verticalGuideCount <= verticalGuides.size() &&
                   Runtime::Ui::UiPresentationProfileSelector{.required = AvailableInput()}.IsValid();
        }

        [[nodiscard]] bool operator==(const UiCanvasPreviewState &) const noexcept = default;
    };

    /** @brief Projected surface properties before compositing, copied on preview refresh. */
    struct UiCanvasPreviewSurface final {
        Runtime::Ui::UiLinearColor fill;
        float opacity{};
    };

    /** @brief Evaluated geometry and measurement for one stable authored element. */
    struct UiCanvasPreviewBox final {
        Runtime::Ui::UiElementId element;
        Runtime::Ui::UiLogicalRect bounds;
        Runtime::Ui::UiLayoutMeasurement measurement;
        std::optional<UiCanvasPreviewSurface> surface;
        Runtime::Ui::UiLogicalRect hitTest{bounds}; /**< Initial layout target including padding and borders, excluding margin. */
    };

    /** @brief Advisory about one initial focus participant before runtime target expansion and clipping. */
    struct UiCanvasSmallTarget final {
        static constexpr auto Minimum =
            static_cast<Runtime::Ui::UiScalar>(Runtime::Ui::DefaultUiAccessibleTargetDips) * Runtime::Ui::UiScalarUnitsPerDip;
        std::size_t position{}; /**< One-based position in the same preview's focus order. */
        Runtime::Ui::UiElementId element;
        Runtime::Ui::UiLogicalExtent extent;
    };

    /** @brief One simulated reference in document order. A missing asset means the reference was omitted. */
    struct UiCanvasPreviewAsset final {
        std::optional<Assets::AssetId> asset;
        /** @brief Index in the retained chain. Zero is a direct match. An asset without an index is neutral. */
        std::optional<std::uint8_t> localeIndex;
    };

    struct UiCanvasSpatialPreview;

    /** @brief Copied actual layout output; a failed refresh discards stale interaction geometry. */
    struct UiCanvasPreview final {
        Runtime::Ui::UiCanvasViewportEvidence viewport;
        Runtime::Ui::UiResolvedScreenCanvas canvas;
        std::optional<Runtime::Ui::UiPresentationProfileId> profile;
        std::vector<UiCanvasPreviewBox> boxes;
        std::vector<Runtime::Ui::UiElementId> focusOrder;      /**< Stable IDs in the preview graph's initial participation order. */
        std::vector<UiCanvasSmallTarget> smallTargets;         /**< Increasing focus positions, prepared only during refresh. */
        std::shared_ptr<const UiCanvasSpatialPreview> spatial; /**< Isolated owner-thread evidence for selection changes. */
        /** @brief Immutable simulation chain for this evaluation. Absent when simulation is disabled. */
        std::shared_ptr<const Runtime::Ui::UiLocaleFallbackChain> assetLocales;
        std::vector<UiCanvasPreviewAsset> localizedAssets;
    };
}  // namespace Horo::Editor
