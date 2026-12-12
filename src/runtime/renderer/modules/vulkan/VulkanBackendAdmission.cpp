#include "VulkanBackendInternal.h"
#include "VulkanRenderBackendErrors.h"

#include <limits>
#include <set>
#include <utility>

namespace Horo::Render::Detail {
    namespace {
        constexpr std::string_view SwapchainExtension{"VK_KHR_swapchain"};

        [[nodiscard]] bool HasGraphicsQueue(const VulkanAdapterCandidate &candidate) noexcept {
            return std::ranges::any_of(candidate.queueFamilies, &VulkanQueueFamily::supportsGraphics);
        }

        [[nodiscard]] bool HasPresentationQueue(const VulkanAdapterCandidate &candidate) noexcept {
            return std::ranges::any_of(candidate.queueFamilies, &VulkanQueueFamily::supportsPresentation);
        }

        [[nodiscard]] bool IsCandidateDataValid(const VulkanAdapterCandidate &candidate) {
            if (!candidate.id.IsValid() || candidate.displayName.empty() || candidate.displayName.size() > 256 ||
                candidate.queueFamilies.size() > 256) {
                return false;
            }
            std::set<std::uint32_t, std::less<>> queueIndices;
            for (const VulkanQueueFamily &queue : candidate.queueFamilies) {
                if (!queueIndices.insert(queue.index).second) {
                    return false;
                }
            }
            return true;
        }

        [[nodiscard]] bool IsEligible(const VulkanAdapterCandidate &candidate, const bool requirePresentation, VulkanExecutionRoute route) {
            return candidate.standardApiVariant && !candidate.portabilitySubset && candidate.driverAllowed && candidate.hostAllowed &&
                   VulkanSupportsVersion(candidate.apiVersion, route) && candidate.requiredFeatures.AreAvailable() &&
                   (route != VulkanExecutionRoute::ShaderFree12Khr || HasShaderFreeVulkanExtensions(candidate.deviceExtensions)) &&
                   HasGraphicsQueue(candidate) &&
                   (!requirePresentation ||
                    (VulkanContains(candidate.deviceExtensions, SwapchainExtension) && candidate.swapchainMaintenance &&
                     VulkanContains(candidate.deviceExtensions, VK_EXT_SWAPCHAIN_MAINTENANCE_1_EXTENSION_NAME) &&
                     HasPresentationQueue(candidate)));
        }

        [[nodiscard]] const ErrorCodeDescriptor &RejectionDescriptor(const VulkanAdapterCandidate &candidate,
                                                                     const bool requirePresentation, VulkanExecutionRoute route) {
            if (!candidate.standardApiVariant || candidate.portabilitySubset) {
                return VulkanBackendErrors::ApiVariantUnsupported;
            }
            if (!VulkanSupportsVersion(candidate.apiVersion, route)) {
                return VulkanBackendErrors::DeviceVersionUnsupported;
            }
            if (route == VulkanExecutionRoute::ShaderFree12Khr && !HasShaderFreeVulkanExtensions(candidate.deviceExtensions))
                return VulkanBackendErrors::DeviceExtensionMissing;
            if (!candidate.requiredFeatures.AreAvailable()) {
                return VulkanBackendErrors::RequiredFeaturesUnavailable;
            }
            if (!candidate.driverAllowed) {
                return VulkanBackendErrors::DriverUnsupported;
            }
            if (!candidate.hostAllowed)
                return VulkanBackendErrors::AdapterRequirementsUnsupported;
            if (!HasGraphicsQueue(candidate)) {
                return VulkanBackendErrors::GraphicsQueueUnavailable;
            }
            if (requirePresentation && !VulkanContains(candidate.deviceExtensions, SwapchainExtension)) {
                return VulkanBackendErrors::DeviceExtensionMissing;
            }
            return requirePresentation ? VulkanBackendErrors::PresentationUnsupported : VulkanBackendErrors::AdapterRequirementsUnsupported;
        }

        [[nodiscard]] std::optional<std::uint32_t> FindCommonQueue(const VulkanAdapterCandidate &candidate) {
            std::optional<std::uint32_t> commonIndex;
            for (const VulkanQueueFamily &queue : candidate.queueFamilies) {
                if (queue.supportsGraphics && queue.supportsPresentation && (!commonIndex.has_value() || queue.index < *commonIndex)) {
                    commonIndex = queue.index;
                }
            }
            return commonIndex;
        }

        [[nodiscard]] std::uint32_t FindMinimumQueue(const VulkanAdapterCandidate &candidate, const bool presentation) {
            std::uint32_t selected = std::numeric_limits<std::uint32_t>::max();
            for (const VulkanQueueFamily &queue : candidate.queueFamilies) {
                const bool supported = presentation ? queue.supportsPresentation : queue.supportsGraphics;
                selected = supported ? std::min(selected, queue.index) : selected;
            }
            return selected;
        }
    }  // namespace

    [[nodiscard]] Result<void> ValidateEnumeration(const VulkanAdapterEnumeration &enumeration) {
        if (enumeration.revision == 0 || enumeration.adapters.size() > 64) {
            return Result<void>::Failure(
                MakeError(VulkanBackendErrors::AdapterDataInvalid, "Physical-device enumeration was oversized or unversioned."));
        }
        if (enumeration.adapters.empty()) {
            return Result<void>::Failure(
                MakeError(VulkanBackendErrors::AdapterRequirementsUnsupported, "No Vulkan physical device was enumerated."));
        }
        std::set<std::string, std::less<>> identities;
        for (const VulkanAdapterCandidate &candidate : enumeration.adapters) {
            if (!IsCandidateDataValid(candidate) || !identities.insert(candidate.id.Value()).second) {
                return Result<void>::Failure(
                    MakeError(VulkanBackendErrors::AdapterDataInvalid, "Physical-device records are malformed or duplicated."));
            }
        }
        return Result<void>::Success();
    }

    [[nodiscard]] Result<const VulkanAdapterCandidate *> SelectExplicitCandidate(const RenderBackendConfig &config,
                                                                                 const VulkanAdapterEnumeration &enumeration,
                                                                                 VulkanExecutionRoute route) {
        if (config.adapterDiscoveryRevision != enumeration.revision) {
            return Result<const VulkanAdapterCandidate *>::Failure(
                MakeError(VulkanBackendErrors::AdapterRevisionStale, "Explicit adapter discovery revision is stale."));
        }
        const auto match = std::ranges::find_if(enumeration.adapters, [&](const VulkanAdapterCandidate &candidate) {
            return candidate.id == *config.adapter;
        });
        if (match == enumeration.adapters.end()) {
            return Result<const VulkanAdapterCandidate *>::Failure(
                MakeError(VulkanBackendErrors::AdapterNotFound, "Requested Vulkan adapter was not enumerated."));
        }
        if (!IsEligible(*match, config.requirePresentation, route)) {
            return Result<const VulkanAdapterCandidate *>::Failure(
                MakeError(RejectionDescriptor(*match, config.requirePresentation, route),
                          "Requested Vulkan adapter does not satisfy the selected device contract."));
        }
        return Result<const VulkanAdapterCandidate *>::Success(std::to_address(match));
    }

    [[nodiscard]] const VulkanAdapterCandidate *SelectAutomaticCandidate(const RenderBackendConfig &config,
                                                                         const VulkanAdapterEnumeration &enumeration,
                                                                         VulkanExecutionRoute route) {
        const VulkanAdapterCandidate *best = nullptr;
        for (const VulkanAdapterCandidate &candidate : enumeration.adapters) {
            if (!IsEligible(candidate, config.requirePresentation, route)) {
                continue;
            }
            if (best == nullptr || candidate.id.Value() < best->id.Value()) {
                best = &candidate;
            }
        }
        return best;
    }

    [[nodiscard]] std::pair<std::uint32_t, std::uint32_t> SelectQueues(const VulkanAdapterCandidate &candidate,
                                                                       const bool requirePresentation) {
        if (const std::optional<std::uint32_t> commonIndex = requirePresentation ? FindCommonQueue(candidate) : std::nullopt;
            commonIndex.has_value()) {
            return {*commonIndex, *commonIndex};
        }
        const std::uint32_t graphics = FindMinimumQueue(candidate, false);
        const std::uint32_t presentation = requirePresentation ? FindMinimumQueue(candidate, true) : graphics;
        return {graphics, requirePresentation ? presentation : graphics};
    }

    bool AdmittedGraphicsComputeAlias(const VulkanAdapterCandidate &candidate, const RenderBackendConfig &config, std::uint32_t graphics) {
        const auto graphicsRole = std::ranges::find(config.queueAssignments, RenderQueueRole::Graphics, &RenderQueueAssignment::role);
        for (const auto &role : config.queueAssignments) {
            if (role.role != RenderQueueRole::Compute)
                continue;
            if (graphicsRole == config.queueAssignments.end() || role.queue != graphicsRole->queue)
                return false;
            const auto family = std::ranges::find(candidate.queueFamilies, graphics, &VulkanQueueFamily::index);
            if (family == candidate.queueFamilies.end() || !family->supportsCompute)
                return false;
        }
        return true;
    }

    [[nodiscard]] Result<std::uint32_t> SelectTransferQueue(const VulkanAdapterCandidate &candidate, const RenderBackendConfig &config,
                                                            const std::uint32_t graphics) {
        const auto graphicsRole = std::ranges::find(config.queueAssignments, RenderQueueRole::Graphics, &RenderQueueAssignment::role);
        const auto transferRole = std::ranges::find(config.queueAssignments, RenderQueueRole::Transfer, &RenderQueueAssignment::role);
        if (graphicsRole == config.queueAssignments.end() || transferRole == config.queueAssignments.end() ||
            !AdmittedGraphicsComputeAlias(candidate, config, graphics))
            return Result<std::uint32_t>::Failure(MakeError(VulkanBackendErrors::UnsupportedOperation,
                                                            "Vulkan compute requires an explicitly proven same-graphics queue alias."));
        if (graphicsRole->queue == transferRole->queue)
            return Result<std::uint32_t>::Success(graphics);
        std::uint32_t transfer = VK_QUEUE_FAMILY_IGNORED;
        for (const auto &queue : candidate.queueFamilies)
            if (queue.index != graphics && queue.supportsTransfer && queue.index < transfer)
                transfer = queue.index;
        if (transfer == VK_QUEUE_FAMILY_IGNORED)
            return Result<std::uint32_t>::Failure(MakeError(VulkanBackendErrors::GraphicsQueueUnavailable,
                                                            "The requested distinct transfer queue has no admitted native "
                                                            "family; explicitly alias roles for a single-queue plan."));
        return Result<std::uint32_t>::Success(transfer);
    }
}  // namespace Horo::Render::Detail
