#pragma once

/**
 * @file VulkanBackendModule.h
 * @brief Private Vulkan loader, adapter, device, and queue composition contracts.
 */

#include "Horo/Runtime/Render/MaterialBindingErrors.h"
#include "Horo/Runtime/Render/NativeReconstructionKernel.h"
#include "Horo/Runtime/Render/RenderBackendRegistry.h"
#include "Horo/Runtime/Render/UiPaintFrameUpload.h"
#include "Horo/Runtime/Render/VfxFrameUpload.h"
#include "VulkanHostGraphicsRequirements.h"

#include <cstdint>
#include <memory>
#include <string>
#include <vector>
#include <vulkan/vulkan.h>

namespace Horo::Render {
    namespace Detail {
        class VulkanEditorGraphicsBridge;
    }

    /**
     * @brief Platform-owned Vulkan loader and presentation attachment.
     *
     * The platform owns loader serialization and any surface needed to answer
     * presentation-support queries. The Vulkan backend owns instances, physical-
     * device enumeration, logical devices, dispatch tables, and queues. Calls are
     * serialized on the host-declared render-capable owner thread.
     */
    class IVulkanLoaderPort {
    public:
        virtual ~IVulkanLoaderPort() = default;

        /** @brief Acquires the one platform loader lease used by this backend. */
        [[nodiscard]] virtual Result<void> AcquireLoader() = 0;
        /** @brief Returns the loader's instance procedure resolver after acquisition. */
        [[nodiscard]] virtual PFN_vkGetInstanceProcAddr GetInstanceProcAddr() noexcept = 0;
        /** @brief Returns the exact platform-selected WSI instance extensions. */
        [[nodiscard]] virtual Result<std::vector<std::string>> RequiredPresentationExtensions() = 0;
        /** @brief Returns exact immutable preflight graphics requirements before native instance/device creation.
         * @return Explicit non-XR empty requirements by default; selected XR ports preserve actual preflight failures.
         */
        [[nodiscard]] virtual Result<VulkanHostGraphicsRequirements> RequiredGraphicsRequirements();
        /** @brief Creates a backend-owned instance using the exact backend-authored request.
         * @param direct Default Vulkan loader entry point. Runtime-selected hosts may mediate the request instead.
         * @param info Borrowed create info, valid for this call only.
         * @return Valid native instance owned by the backend, or a failure with no transferred ownership.
         */
        [[nodiscard]] virtual Result<VkInstance> CreateGraphicsInstance(PFN_vkCreateInstance direct, const VkInstanceCreateInfo &info);
        /** @brief Admits one same-instance physical device against the selected host's runtime requirement.
         * @param instance Existing backend-owned instance. @param physical Candidate from that instance.
         * @return True for an exact eligible device, false for another candidate, or original runtime query failure.
         */
        [[nodiscard]] virtual Result<bool> AcceptPhysicalDevice(VkInstance instance, VkPhysicalDevice physical);
        /** @brief Creates a backend-owned logical device using the exact authored queues, extensions and feature chain.
         * @param direct Default Vulkan loader entry point. Runtime-selected hosts may mediate the request instead.
         * @param physical Exact admitted physical device on the backend's live instance.
         * @param info Borrowed create info, valid for this call only.
         * @return Valid native device owned by the backend, or a failure with no transferred ownership.
         */
        [[nodiscard]] virtual Result<VkDevice> CreateGraphicsDevice(PFN_vkCreateDevice direct, VkPhysicalDevice physical,
                                                                    const VkDeviceCreateInfo &info);
        /** @brief Creates a surface for exactly the supplied backend-owned instance.
         * @param instance Initialized instance enabling this port's required WSI extensions.
         * @return Native surface, or typed unsupported/native failure. The runtime owns the returned lease.
         * @details Called before physical-device enumeration. No second instance or device may be created.
         */
        [[nodiscard]] virtual Result<VkSurfaceKHR> CreatePresentationSurface(VkInstance instance);
        /** @brief Destroys only the matching instance's surface after all device presentation work drains. */
        virtual void DestroyPresentationSurface(VkInstance instance, VkSurfaceKHR surface) noexcept;
        /** @brief Tests actual-surface presentation support for one native queue family. */
        [[nodiscard]] virtual Result<bool> SupportsPresentation(VkPhysicalDevice device, std::uint32_t queueFamily) = 0;
        /** @brief Applies the host's versioned driver-admission rules to one native device. */
        [[nodiscard]] virtual Result<bool> IsDriverAllowed(const VkPhysicalDeviceProperties &properties) = 0;
        /** @brief Releases the loader after all descendant Vulkan objects are destroyed. */
        virtual void ReleaseLoader() noexcept = 0;
    };

    /** @brief Required Vulkan 1.3 feature bits queried before logical-device creation. */
    struct VulkanRequiredFeatures {
        bool dynamicRendering{false};
        bool synchronization2{false};
        bool timelineSemaphore{false};

        /** @brief Reports whether every baseline feature is available. */
        [[nodiscard]] constexpr bool AreAvailable() const noexcept {
            return dynamicRendering && synchronization2 && timelineSemaphore;
        }
    };

    /** @brief Queue-family facts used for graphics and optional presentation selection. */
    struct VulkanQueueFamily {
        std::uint32_t index{0};
        bool supportsGraphics{false};
        bool supportsPresentation{false};
        bool supportsTransfer{false};
        bool supportsCompute{false};        /**< Actual VK_QUEUE_COMPUTE_BIT; graphics alone never implies compute. */
        std::uint32_t timestampValidBits{}; /**< Zero when the family does not support GPU timestamps. */
    };

    /** @brief Native-free Vulkan physical-device facts returned by the platform runtime seam. */
    struct VulkanAdapterCandidate {
        RenderAdapterId id;
        std::string displayName;
        RenderAdapterKind kind{RenderAdapterKind::Unknown};
        std::uint64_t dedicatedVideoMemoryBytes{0};
        VulkanApiVersion apiVersion;
        std::uint32_t driverVersion{0};
        VulkanRequiredFeatures requiredFeatures;
        std::vector<std::string> deviceExtensions;
        std::vector<VulkanQueueFamily> queueFamilies;
        bool standardApiVariant{true};
        bool portabilitySubset{false};
        bool driverAllowed{true};
        bool hostAllowed{true};           /**< Actual selected runtime's physical-device admission, independent of driver qualification. */
        bool vertexLayerRouting{false};   /**< Queried optional shaderOutputLayer feature; never part of baseline admission. */
        bool swapchainMaintenance{false}; /**< Actual optional feature; required only for interactive present-resource retirement. */
        bool shaderDemote{false};         /**< Queried optional fragment demotion support; never part of baseline admission. */
    };

    /** @brief One bounded physical-device enumeration and its non-zero revision. */
    struct VulkanAdapterEnumeration {
        std::uint64_t revision{0};
        std::vector<VulkanAdapterCandidate> adapters;
    };

    /** @brief Loader and instance facts queried before creating a Vulkan instance. */
    struct VulkanLoaderCapabilities {
        VulkanApiVersion apiVersion;
        std::vector<std::string> instanceExtensions;
        std::vector<std::string> layers;
        bool hasInstanceVersionQuery{false};
        bool standardApiVariant{true};
    };

    /** @brief Exact instance creation request derived from host and platform requirements. */
    struct VulkanInstanceRequest {
        VulkanApiVersion apiVersion;
        std::vector<std::string> enabledExtensions;
        bool enableValidation{false};
        VulkanExecutionRoute route{VulkanExecutionRoute::Core13};
    };

    /** @brief Exact selected queue and feature request for logical-device creation. */
    struct VulkanDeviceRequest {
        RenderAdapterId adapter;
        std::uint32_t graphicsQueueFamily{0};
        std::uint32_t presentationQueueFamily{0};
        std::uint32_t transferQueueFamily{0};
        VulkanRequiredFeatures enabledFeatures;
        std::vector<std::string> enabledExtensions;
        std::vector<RenderQueueAssignment> queueAssignments;
        std::uint32_t maxFramesInFlight{2};
        bool enableVertexLayerRouting{false};   /**< Exact optional feature request captured before VkDevice creation. */
        bool enableSwapchainMaintenance{false}; /**< Requires admitted extension and instance dependencies; never enabled headless. */
        bool enableShaderDemote{false};         /**< Exact supported optional shader demotion feature enabled on the logical device. */
        VulkanExecutionRoute route{VulkanExecutionRoute::Core13};
    };

    /**
     * @brief Backend-owned native Vulkan runtime seam used for policy tests.
     *
     * The production implementation acquires the platform loader and owns
     * instance/device dispatch. Tests replace it with deterministic native-free
     * behavior. Every method is invoked
     * synchronously on one render-capable owner thread. Release methods are
     * idempotent and must tolerate partial initialization.
     */
    class IVulkanRuntimePort {
    public:
        virtual ~IVulkanRuntimePort() = default;

        /** @brief Acquires one host loader lease without creating an instance. */
        [[nodiscard]] virtual Result<void> AcquireLoader() = 0;
        /** @brief Queries loader entry points, version, extensions, and layers. */
        [[nodiscard]] virtual Result<VulkanLoaderCapabilities> QueryLoaderCapabilities() = 0;
        /** @brief Returns platform-selected WSI instance extensions, empty for headless use. */
        [[nodiscard]] virtual Result<std::vector<std::string>> RequiredPresentationExtensions() = 0;
        /** @brief Returns the exact retained immutable requirements; explicit host errors remain fallible. */
        [[nodiscard]] virtual Result<VulkanHostGraphicsRequirements> RequiredGraphicsRequirements();
        /** @brief Creates the instance and its instance-owned dispatch table. */
        [[nodiscard]] virtual Result<void> CreateInstance(const VulkanInstanceRequest &request) = 0;
        /** @brief Enumerates at most maxAdapters physical-device records. */
        [[nodiscard]] virtual Result<VulkanAdapterEnumeration> EnumeratePhysicalDevices(std::uint32_t maxAdapters) = 0;
        /** @brief Creates the logical device, device dispatch, and requested queues. */
        [[nodiscard]] virtual Result<void> CreateDevice(const VulkanDeviceRequest &request) = 0;
        /** @brief Releases device queues, device dispatch, and the logical device. */
        virtual void DestroyDevice() noexcept = 0;
        /** @brief Releases instance dispatch and the instance. */
        virtual void DestroyInstance() noexcept = 0;
        /** @brief Releases the loader lease after every descendant object is gone. */
        virtual void ReleaseLoader() noexcept = 0;
    };

    /** @brief Optional provider for the production runtime's resource realization backend. */
    class IVulkanResourcePort {
    public:
        virtual ~IVulkanResourcePort() = default;

        /** @brief Returns the device-owned backend after logical-device initialization. */
        [[nodiscard]] virtual IRenderResourceBackend *ResourceBackend() noexcept = 0;

        /** @brief Exact selected-device resource facts; empty means no published generic resource capability. */
        [[nodiscard]] virtual RenderCapabilitySnapshot ResourceCapabilities() const noexcept {
            return {};
        }
    };

    /** @brief Optional production device command owner; fake admission-only runtimes need not claim execution. */
    class IVulkanCommandPort {
    public:
        virtual ~IVulkanCommandPort() = default;

        /** @brief Reports actual initialized WSI ownership independently of offscreen command support. */
        [[nodiscard]] virtual bool SupportsWindowPresentation() const noexcept {
            return false;
        }

        /** @brief Polls bounded acquisition and retirement for an explicitly realized output. */
        [[nodiscard]] virtual Result<bool> PollPresentationAvailability(FramebufferExtent extent);
        /** @brief Realizes an explicit idle output transition; DrawableUnavailable retains its native debt for retry. */
        [[nodiscard]] virtual Result<void> ResizePresentation(FramebufferExtent extent, PresentMode mode);
        /** @brief Observes the realized unmanaged SDR output. @return Exact attachment facts or typed unavailable/unsupported. */
        [[nodiscard]] virtual Result<RenderPresentationOutput> ObservePresentationOutput() const;
        /** @brief Starts an offscreen frame in preallocated native storage. */
        [[nodiscard]] virtual Result<FrameToken> BeginFrame(const FrameDescriptor &descriptor) = 0;
        /** @brief Encodes exact typed graph submissions, retaining the frontend's one completion lease. */
        [[nodiscard]] virtual Result<void> ExecuteGraph(const RenderGraphExecutionRequest &request) = 0;

        /** @brief Reports native material commands independently of graph-only fake ports. */
        [[nodiscard]] virtual bool SupportsMaterialCommands() const noexcept {
            return false;
        }

        /** @brief Reports exact graphics recording and graph attachment support. */
        [[nodiscard]] virtual bool SupportsGraphMaterialRaster() const noexcept {
            return false;
        }

        /** @brief Records reflected draws through this same device command owner. */
        [[nodiscard]] virtual Result<void> ExecuteMaterialPass(const RenderMaterialExecutionRequest &) {
            return Result<void>::Failure(MakeError(MaterialBindingErrors::Unsupported));
        }

        /** @brief Publishes a prepared VFX block only through the canonical command owner's retirement proof. */
        [[nodiscard]] virtual Result<void> UpdateVfxFrame(const NativeVfxFrameUpdate &) {
            return Result<void>::Failure(MakeError(VfxFrameErrors::Unavailable));
        }

        /** @brief Publishes a complete UI slot through the exact native completion owner. */
        [[nodiscard]] virtual Result<void> UpdateUiPaintFrame(const NativeUiPaintFrameUpdate &) {
            return Result<void>::Failure(MakeError(UiPaintFrameErrors::Unavailable));
        }

        /** @brief Realizes exact offline UI paint through this device's shared command owner. */
        [[nodiscard]] virtual Result<std::shared_ptr<IResidentUiPaintKernel>> RealizeUiPaintKernel(const CookedUiPaintKernel &) {
            return Result<std::shared_ptr<IResidentUiPaintKernel>>::Failure(MakeError(UiPaintFrameErrors::Unavailable));
        }

        /** @brief Cold realization through the device's canonical reconstruction command owner. */
        [[nodiscard]] virtual Result<std::shared_ptr<IResidentNativeReconstructionKernel>> RealizeNativeReconstructionKernel(
            const CookedNativeReconstructionKernel &) {
            return Result<std::shared_ptr<IResidentNativeReconstructionKernel>>::Failure(
                MakeError(NativeReconstructionErrors::Unsupported));
        }

        [[nodiscard]] virtual Result<NativeVfxGpuPreparationResources> QueryVfxGpuNativePreparationResources(
            const VfxGpuSimulationDescriptor &descriptor) const {
            return Result<NativeVfxGpuPreparationResources>::Failure(MakeError(MaterialBindingErrors::Unsupported));
        }

        [[nodiscard]] virtual Result<std::shared_ptr<IResidentVfxGpuKernel>> RealizeVfxGpuPrograms(const CookedVfxGpuPrograms &programs) {
            return Result<std::shared_ptr<IResidentVfxGpuKernel>>::Failure(MakeError(MaterialBindingErrors::Unsupported));
        }

        [[nodiscard]] virtual Result<std::shared_ptr<IResidentVfxGpuSimulation>> PrepareNativeVfxGpuSimulation(
            const NativeVfxGpuSimulationPreparation &preparation) {
            return Result<std::shared_ptr<IResidentVfxGpuSimulation>>::Failure(MakeError(MaterialBindingErrors::Unsupported));
        }

        [[nodiscard]] virtual Result<std::size_t> PollNativeVfxGpuReceipts(const std::shared_ptr<IResidentVfxGpuSimulation> &simulation,
                                                                           std::span<NativeGpuVfxStepReceipt> destination) {
            return Result<std::size_t>::Failure(MakeError(MaterialBindingErrors::Unsupported));
        }

        [[nodiscard]] virtual Result<std::size_t> CopyCompletedVfxGpuObservation(
            const std::shared_ptr<IResidentVfxGpuSimulation> &simulation, const VfxGpuStepIdentity &step,
            std::span<std::byte> destination) {
            return Result<std::size_t>::Failure(MakeError(MaterialBindingErrors::Unsupported));
        }

        [[nodiscard]] virtual Result<void> DiscardCompletedVfxGpuObservation(const std::shared_ptr<IResidentVfxGpuSimulation> &simulation,
                                                                             const VfxGpuStepIdentity &step) {
            return Result<void>::Failure(MakeError(MaterialBindingErrors::Unsupported));
        }

        /** @brief Admits GUI ownership on the existing frame; only real matching native ports implement this. */
        [[nodiscard]] virtual Result<void> PrepareGuiComposition(const GuiCompositionRequest &) {
            return Result<void>::Failure(MakeError(MaterialBindingErrors::Unsupported));
        }

        /** @brief Submits the active offscreen frame without CPU waiting. */
        [[nodiscard]] virtual Result<void> SubmitFrame(FrameToken frame) = 0;
        /** @brief Discards only unsent active-frame command tickets. */
        virtual void AbortFrame(FrameToken frame) noexcept = 0;

        /** @copydoc IRenderBackend::ObserveGraphSubmissionAcceptance */
        [[nodiscard]] virtual std::optional<bool> ObserveGraphSubmissionAcceptance(RenderTimelinePoint, std::uint64_t) const noexcept {
            return std::nullopt;
        }

        [[nodiscard]] virtual Result<bool> ObserveSubmission(const RenderCpuWait &wait) = 0;
        /** @brief Closes native command admission and cancels unsent work. */
        [[nodiscard]] virtual Result<void> BeginShutdownCommands() = 0;
        /** @brief Polls exact command retirement before device/instance destruction. */
        [[nodiscard]] virtual Result<RenderBackendDrainProgress> PollCommandDrain() = 0;
    };

    /** @brief Returns inert native-free module metadata for host window planning. */
    [[nodiscard]] const RenderBackendModuleInfo &GetVulkanRenderBackendModuleInfo() noexcept;

    /**
     * @brief Creates an inert bounded Vulkan adapter-discovery service.
     * @param runtimePort Borrowed platform runtime port that outlives the service.
     * @return Owned discovery service; native acquisition occurs only in Discover.
     */
    [[nodiscard]] std::unique_ptr<IRenderAdapterDiscovery> CreateVulkanAdapterDiscovery(IVulkanLoaderPort &loaderPort);

    /**
     * @brief Registers the Vulkan backend using a host-owned loader/runtime port.
     * @param registry Host composition registry.
     * @param loaderPort Borrowed platform loader port that outlives the registry and all created backends.
     * @return Registration result; no loader, instance, device, or queue is acquired.
     */
    [[nodiscard]] Result<void> RegisterVulkanRenderBackend(RenderBackendRegistry &registry, IVulkanLoaderPort &loaderPort,
                                                           Detail::VulkanEditorGraphicsBridge *editorBridge = nullptr);
}  // namespace Horo::Render
