#include "UiDiagnosticDescriptors.h"

#include "Horo/Runtime/Ui/UiScreenTransition.h"

#include <algorithm>
#include <array>

namespace Horo::Runtime::Ui::DiagnosticsInternal {
    namespace {
        const std::array core{
            &UiScreenTransitionErrors::Invalid,
            &UiScreenTransitionErrors::Busy,
            &UiScreenTransitionErrors::Timeout,
            &UiErrors::LayoutCandidateBusy,
            &UiErrors::StyleCandidateBusy,
            &UiErrors::StyleReferenceInvalid,
            &UiErrors::StyleInvalid,
            &UiErrors::StyleTypeMismatch,
            &UiErrors::ClockInputInvalid,
            &UiErrors::ClockSourceStale,
            &UiErrors::ClockOverflow,
            &UiErrors::ClockUnavailable,
            &UiErrors::AnimationPolicyInvalid,
            &UiErrors::AnimationTargetStale,
            &UiErrors::AnimationConflict,
            &UiErrors::AnimationBudgetExceeded,
            &UiErrors::AnimationLifecycleUnavailable,
            &UiErrors::AnimationStorageExhausted,

            &UiErrors::IdentityInvalid,
            &UiErrors::OwnershipGenerationInvalid,
            &UiErrors::HandleMalformed,
            &UiErrors::HandleOwnerMismatch,
            &UiErrors::HandleStale,
            &UiErrors::RevisionInvalid,
            &UiErrors::RevisionStale,
            &UiErrors::GenerationExhausted,
            &UiErrors::DocumentInvalid,
            &UiErrors::DocumentDuplicateIdentity,
            &UiErrors::DependencyInvalid,
            &UiErrors::LocaleInvalid,
            &UiErrors::LocaleFallbackChainInvalid,
            &UiErrors::LocalizedKeyInvalid,
            &UiErrors::LocalizedMessageInvalid,
            &UiErrors::LocalizedArgumentInvalid,
            &UiErrors::LocalizedArgumentConflict,
            &UiErrors::LocalizedArgumentCapacityExceeded,
            &UiErrors::LocalizedAssetReferenceInvalid,
            &UiErrors::LocalizedAssetVariantConflict,
            &UiErrors::LocalizedAssetUnavailable,
            &UiErrors::CapacityExceeded,
            &UiErrors::PayloadInvalid,
            &UiErrors::CookedFormatUnsupported,
            &UiErrors::CookedPayloadMalformed,
            &UiErrors::AssetMissing,
            &UiErrors::AssetTypeMismatch,
            &UiErrors::AssetIdentityMismatch,
            &UiErrors::AssetTargetMismatch,
            &UiErrors::AssetRegistryStale,
            &UiErrors::AssetPayloadEmpty,
            &UiErrors::AssetBudgetExceeded,
            &UiErrors::AssetLoadQueueFull,
            &UiErrors::AssetLoadNotReady,
            &UiErrors::AssetLoadConsumed,
            &UiErrors::AssetLoadShutdown,
            &UiErrors::AssetLoadCancelled,
            &UiErrors::CanvasReferenceInvalid,
            &UiErrors::CanvasSpaceInvalid,
            &UiErrors::CanvasSpaceModeMismatch,
            &UiErrors::CanvasSpaceOverflow,
            &UiErrors::InstanceStateInvalid,
            &UiErrors::ElementTreeInvalid,
            &UiErrors::ElementTreeIdentityConflict,
            &UiErrors::StructuralCommandInvalid,
            &UiErrors::StructuralCommandConflict,
            &UiErrors::ElementTreeLifecycleUnavailable,
            &UiErrors::LayoutInvalid,
            &UiErrors::LayoutConstraintConflict,
            &UiErrors::LayoutIntrinsicUnavailable,
            &UiErrors::LayoutSourceStale,
            &UiErrors::PresentationProfileMalformed,
            &UiErrors::PresentationProfileSourceStale,
            &UiErrors::PresentationProfileUnsupported,
            &UiErrors::PresentationProfileForeignIdentity,

            &UiErrors::LayoutNonConvergent,
            &UiErrors::LayoutSnapshotStorageExhausted,
            &UiErrors::LayoutLifecycleUnavailable,
            &UiErrors::LayoutClipInvalid,
            &UiErrors::LayoutClipSourceStale,
            &UiErrors::LayoutClipSnapshotStorageExhausted,
            &UiErrors::LayoutClipLifecycleUnavailable,
            &UiErrors::HitTestInvalid,
            &UiErrors::HitTestSourceStale,
            &UiErrors::HitTestNotPresented,
            &UiErrors::HitTestSnapshotStorageExhausted,
            &UiErrors::HitTestLifecycleUnavailable,
            &UiErrors::RenderSnapshotInvalid,
            &UiErrors::RenderCommandInvalid,
            &UiErrors::RenderResourceReferenceInvalid,
            &UiErrors::RenderSnapshotStorageExhausted,
            &UiErrors::RenderSnapshotLifecycleUnavailable,
            &UiErrors::RenderCompositionCapacityExceeded,
            &UiErrors::RenderCompositionInvalid,
            &UiErrors::RenderPresentationInvalid,
            &UiErrors::RenderPresentationStale,
            &UiErrors::ImageResourceInvalid,
            &UiErrors::ImageRegionInvalid,
            &UiErrors::ImageResidencyInvalid,
            &UiErrors::ImageResourceStorageExhausted,
            &UiErrors::ImageResourceLifecycleUnavailable,
            &UiErrors::EventDispatchInvalid,
            &UiErrors::EventDispatchSourceStale,
            &UiErrors::EventDispatchModalBoundaryViolation,
            &UiErrors::EventDispatchCapacityExceeded,
            &UiErrors::EventDispatchRouteInvalidated,
            &UiErrors::EventDispatchReentrant,
            &UiErrors::EventDispatchHandlerFailed,
            &UiErrors::EventDispatchLifecycleUnavailable,
            &UiErrors::DiagnosticInvalid,
            &UiErrors::DiagnosticUnsupported,
        };
        const std::array textLayout{
            &UiErrors::TextLayoutInputInvalid,    &UiErrors::TextLayoutSourceStale,      &UiErrors::TextLayoutCapacityExceeded,
            &UiErrors::TextLayoutEllipsisInvalid, &UiErrors::TextLayoutStorageExhausted, &UiErrors::TextLayoutLifecycleUnavailable,
        };
        const std::array textShaping{
            &UiErrors::TextInputInvalid,          &UiErrors::TextFeatureInvalid,       &UiErrors::TextFontInvalid,
            &UiErrors::TextFallbackInvalid,       &UiErrors::TextMissingCoverage,      &UiErrors::TextShapeInvalid,
            &UiErrors::TextShapeStorageExhausted, &UiErrors::TextLifecycleUnavailable,
        };
        const std::array glyphAtlas{
            &UiErrors::GlyphAtlasInputInvalid,
            &UiErrors::GlyphAtlasSourceStale,
            &UiErrors::GlyphAtlasCapacityExceeded,
            &UiErrors::GlyphAtlasPressure,
            &UiErrors::GlyphAtlasFallbackUnavailable,
            &UiErrors::GlyphAtlasUploadInvalid,
            &UiErrors::GlyphAtlasUploadCapacityExceeded,
            &UiErrors::GlyphAtlasUploadStale,
            &UiErrors::GlyphAtlasUploadInvalidTransition,
            &UiErrors::GlyphAtlasFrameInvalid,
            &UiErrors::GlyphAtlasFrameCapacityExceeded,
            &UiErrors::GlyphAtlasFrameInFlight,
            &UiErrors::GlyphAtlasEvictionInvalid,
            &UiErrors::GlyphAtlasResetInvalid,
            &UiErrors::GlyphAtlasResetBusy,
            &UiErrors::GlyphAtlasLifecycleUnavailable,
            &UiErrors::GlyphAtlasUploadInFlight,
        };
        const std::array actions{
            &UiErrors::ActionInvalid,
            &UiErrors::ActionPayloadInvalid,
            &UiErrors::ActionPayloadCapacityExceeded,
            &UiErrors::ActionCommandInvalid,
            &UiErrors::ActionQueueCapacityExceeded,
            &UiErrors::ActionSourceStale,
            &UiErrors::ActionResultInvalid,
            &UiErrors::ActionResultStale,
            &UiErrors::ActionHandlerFailed,
            &UiErrors::ActionLifecycleUnavailable,
            &UiErrors::AsyncActionCapacityExceeded,
            &UiErrors::AsyncActionBusy,
            &UiErrors::AsyncActionProgressInvalid,
            &UiErrors::AsyncActionAlreadyTerminal,
            &UiErrors::AsyncActionFailureInvalid,
            &UiErrors::NavigationInvalid,
        };
        const std::array bindings{
            &UiErrors::BindingDescriptorInvalid,  &UiErrors::BindingSchemaInvalid,   &UiErrors::BindingSchemaIncompatible,
            &UiErrors::BindingProviderUnknown,    &UiErrors::BindingPropertyUnknown, &UiErrors::BindingPropertySignatureMismatch,
            &UiErrors::BindingDescriptorConflict, &UiErrors::BindingAccessInvalid,   &UiErrors::BindingTypeMismatch,
            &UiErrors::BindingConverterInvalid,   &UiErrors::BindingFallbackInvalid, &UiErrors::BindingUpdatePolicyInvalid,
            &UiErrors::BindingCapacityExceeded,   &UiErrors::BindingValueInvalid,    &UiErrors::BindingLifecycleUnavailable,
        };
        const std::array pointerCapture{
            &UiErrors::PointerCaptureInvalid, &UiErrors::PointerCaptureSourceStale,      &UiErrors::PointerCaptureInteractionStale,
            &UiErrors::PointerCaptureBusy,    &UiErrors::PointerCaptureCapacityExceeded, &UiErrors::PointerCaptureLifecycleUnavailable,
        };
        const std::array controls{
            &UiErrors::ControlDescriptorInvalid, &UiErrors::ControlInputInvalid,         &UiErrors::ControlSourceStale,
            &UiErrors::ControlDefaultPending,    &UiErrors::ControlDefaultInvalid,       &UiErrors::ControlCapacityExceeded,
            &UiErrors::ControlSequenceInvalid,   &UiErrors::ControlLifecycleUnavailable,
        };
        const std::array focus{
            &UiErrors::FocusInvalid,
            &UiErrors::FocusSourceStale,
            &UiErrors::FocusTargetUnavailable,
            &UiErrors::FocusModalBoundaryViolation,
            &UiErrors::FocusCapacityExceeded,
            &UiErrors::FocusModalCapacityExceeded,
            &UiErrors::FocusModalStale,
            &UiErrors::FocusScopeMismatch,
            &UiErrors::FocusLifecycleUnavailable,
        };
        const std::array renderGeometry{
            &UiErrors::RenderGeometryInvalid,
            &UiErrors::RenderGeometryCapacityExceeded,
            &UiErrors::RenderGeometryStorageExhausted,
            &UiErrors::RenderGeometryLifecycleUnavailable,
        };
        const std::array accessibility{
            &UiErrors::AccessibilitySchemaInvalid,        &UiErrors::AccessibilityRoleInvalid,
            &UiErrors::AccessibilityStateInvalid,         &UiErrors::AccessibilityValueInvalid,
            &UiErrors::AccessibilityRangeInvalid,         &UiErrors::AccessibilitySelectionInvalid,
            &UiErrors::AccessibilityTextInvalid,          &UiErrors::AccessibilityNameMissing,
            &UiErrors::AccessibilityRelationInvalid,      &UiErrors::AccessibilityActionInvalid,
            &UiErrors::AccessibilityContributorInvalid,   &UiErrors::AccessibilitySnapshotInvalid,
            &UiErrors::AccessibilitySnapshotSourceStale,  &UiErrors::AccessibilitySnapshotStorageExhausted,
            &UiErrors::AccessibilityLifecycleUnavailable, &UiErrors::AccessibilityActionStale,
            &UiErrors::AccessibilityActionRejected,       &UiErrors::AccessibilityFocusConflict,
            &UiErrors::VisualAccessibilityInvalid,
            &UiErrors::CaptionInvalid,
            &UiErrors::CaptionCapacityExceeded,
        };
        const std::array capabilities{
            &UiErrors::CapabilityUnavailable,
            &UiErrors::CapabilityDenied,
            &UiErrors::CapabilityRevoked,
            &UiErrors::CapabilityWrongThread,
            &UiErrors::CapabilityBusy,
            &UiErrors::CapabilityUnsupported,
        };
        const std::array serialization{
            &UiErrors::DocumentSchemaUnsupported,
            &UiErrors::DocumentSerializationInvalid,
            &UiErrors::DocumentPayloadTooLarge,
            &UiErrors::DocumentDuplicateProperty,
            &UiErrors::DocumentReferenceInvalid,
            &UiErrors::DocumentHierarchyInvalid,
            &UiErrors::DocumentRouteInvalid,
            &UiErrors::DocumentMigrationMissing,
            &UiErrors::DocumentMigrationInvalid,
        };
        const std::array styles{
            &UiErrors::StyleIdentityConflict,
            &UiErrors::StyleCycle,
            &UiErrors::StyleStateInvalid,
            &UiErrors::StyleSourceStale,
            &UiErrors::StyleSnapshotStorageExhausted,
            &UiErrors::StyleLifecycleUnavailable,
        };
        const std::array navigationFeedback{
            &UiErrors::NavigationCapabilityUnsupported,
            &UiErrors::FeedbackInvalid,
            &UiErrors::FeedbackSourceStale,
            &UiErrors::FeedbackCapacityExceeded,
            &UiErrors::FeedbackLifecycleUnavailable,
            &UiErrors::FeedbackConsumerFailed,
        };
        const std::array routes{
            &UiErrors::RouteStackInvalid,
            &UiErrors::RouteOperationInvalid,
            &UiErrors::RouteOperationStale,
            &UiErrors::RouteOperationReentrant,
            &UiErrors::RouteOperationAlreadyCompleted,
            &UiErrors::RouteOperationLifecycleUnavailable,
        };

        /** @brief Keeps storage size and declaration order tied to the same descriptor groups. */
        template <std::size_t... Sizes>
        auto Combine(const std::array<const ErrorCodeDescriptor *, Sizes> &...groups) {
            std::array<const ErrorCodeDescriptor *, (Sizes + ...)> combined{};
            auto output = combined.begin();
            ((output = std::ranges::copy(groups, output).out), ...);
            return combined;
        }

        const auto descriptors = Combine(core, textLayout, textShaping, glyphAtlas, pointerCapture, actions, bindings, controls, focus,
                                         renderGeometry, accessibility, capabilities, serialization, styles, navigationFeedback, routes);
    }  // namespace

    std::span<const ErrorCodeDescriptor *const> ErrorDescriptors() noexcept {
        return descriptors;
    }
}  // namespace Horo::Runtime::Ui::DiagnosticsInternal
