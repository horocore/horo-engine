#pragma once

/** @file OpenXRVulkanSwapchain.h
 * @brief Non-installed concrete OpenXR/Vulkan runtime-image translation into Renderer.
 */

#include "OpenXRSwapchain.h"
#include "VulkanExternalImages.h"

#include <openxr/openxr_platform.h>

namespace Horo::Render {
    struct RenderCapabilitySnapshot;
}

namespace Horo::XR::OpenXRInternal {
    /** @brief Exact sampled attachment formats compatible with the selected Vulkan and native runtime. */
    struct OpenXRVulkanReprojectionFormats final {
        Render::RenderTextureFormat motion;
        Render::RenderTextureFormat depth;
    };

    /** @brief Finds a complete native-advertised motion/depth tuple with single-sample Vulkan attachment support.
     * @param renderer
     * Selected device capabilities. @param offered Exact native swapchain format publication.
     * @param extent Observed extent used for
     * the cold support check. @return Compatible tuple or no optional path.
     */
    [[nodiscard]] std::optional<OpenXRVulkanReprojectionFormats> SelectOpenXRVulkanReprojectionFormats(
        const Render::RenderCapabilitySnapshot &renderer, std::span<const std::int64_t> offered, Render::FramebufferExtent extent);

    /** @brief Selects an opaque, single-sample primary stereo color target from real runtime and renderer census.
     * @return Exact two-layer descriptor or typed rejection when the runtime or renderer does not admit the tuple.
     */
    [[nodiscard]] Result<Render::RenderTextureDescriptor> SelectOpenXRStereoProjectionColor(
        const Render::RenderCapabilitySnapshot &renderer, const NativeSystemCensus &system, const NativeSessionCensus &session);

    /**
     * @brief Concrete official Vulkan image enumeration and canonical frontend import/retirement adapter.
     * @details The graphics binding is the exact stable storage used to create the native session,
     * not a second selected device. Host graphics/device/session/owner/frontend outlive Reset and
     * successful swapchain Close. Before PollRelease, the host polls its canonical frontend submission
     * points; this adapter observes retirement and never asserts completion from submitted values.
     * Optional motion/density/foveation paths remain unavailable until their full qualified contract
     * exists. Color/depth import is bounded N-layer, single-sample, without native allocation adoption.
     */
    class OpenXRVulkanSwapchainImages final : public IOpenXRSwapchainImages {
    public:
        /** @brief Borrows the exact composed frontend, session graphics port/binding and Horo graphics queue.
         * @param frontend Canonical selected renderer whose completion retires every fresh import.
         * @param graphics Same session graphics admission owner.
         * @param binding Stable same-device native session binding, retained through Reset.
         * @param queue Exact bound Horo graphics queue; no alternate queue is created.
         * @param views Actual selected-device image-view dispatch, retained through native view destruction.
         */
        OpenXRVulkanSwapchainImages(Render::RenderFrontend &frontend, IOpenXRGraphicsBinding &graphics,
                                    const XrGraphicsBindingVulkanKHR &binding, Render::RenderQueueId queue,
                                    Render::Detail::VulkanExternalViewDispatch views);
        ~OpenXRVulkanSwapchainImages() override;
        OpenXRVulkanSwapchainImages(const OpenXRVulkanSwapchainImages &) = delete;
        OpenXRVulkanSwapchainImages &operator=(const OpenXRVulkanSwapchainImages &) = delete;
        /** @brief Binds once before native creation; owner and translator share the same control thread. */
        [[nodiscard]] Result<void> Bind(OpenXRSwapchain &owner);
        [[nodiscard]] Result<void> Validate(const NativeSwapchainRequest &request) const override;
        [[nodiscard]] Result<std::int64_t> SelectFormat(const NativeSwapchainRequest &request,
                                                        std::span<const std::int64_t> formats) const override;
        [[nodiscard]] Result<void> Enumerate(const NativeSwapchainRequest &request, std::uint32_t count,
                                             const IOpenXRSwapchainImageEnumeration &enumeration) override;
        [[nodiscard]] Result<void> ValidatePrepared(const NativePreparedReprojectionSwapchain &allocation) const override;
        [[nodiscard]] Result<std::int64_t> SelectPreparedFormat(const NativePreparedReprojectionSwapchain &allocation,
                                                                std::span<const std::int64_t> formats) const override;
        [[nodiscard]] Result<void> EnumeratePrepared(const NativePreparedReprojectionSwapchain &allocation, std::uint32_t count,
                                                     const IOpenXRSwapchainImageEnumeration &enumeration) override;
        [[nodiscard]] Result<void> AdoptPrepared(const NativeSwapchainRequest &request) override;
        [[nodiscard]] Result<std::int64_t> SelectPreparedColorFormat(const Render::RenderTextureDescriptor &texture,
                                                                     std::span<const std::int64_t> formats) const override;
        [[nodiscard]] Result<void> EnumeratePreparedColor(const Render::RenderTextureDescriptor &texture, std::uint32_t count,
                                                          const IOpenXRSwapchainImageEnumeration &enumeration) override;
        /** @brief Copies cold ordinary color allocation facts from the same prepared Vulkan source.
         * @return Exact descriptor, acquire/final state and selected device, or typed unprepared/stale refusal.
         * @pre Owner lane after StageColorProjection and before adoption. No image is imported or made available.
         */
        [[nodiscard]] Result<Render::Detail::RenderExternalTextureFacts> PreparedColorFacts() const;
        [[nodiscard]] Result<Render::RenderTextureHandle> Import(const NativeSwapchainRequest &request, const XRSwapchainImageId &image,
                                                                 std::uint32_t index) override;
        [[nodiscard]] Result<void> Retire(Render::RenderTextureHandle texture) override;
        [[nodiscard]] Result<bool> RetirementComplete(Render::RenderTextureHandle texture) override;
        [[nodiscard]] Result<void> Reset() override;

    private:
        /** @brief Validates the same selected Vulkan allocation shape for staged and active graphics ownership. */
        [[nodiscard]] Result<void> ValidateAllocation(const Render::RenderTextureDescriptor &texture, NativeSwapchainRole role,
                                                      NativeSwapchainFoveation foveation) const;
        /** @brief Fences a cold color target against the same frontend and current renderer-owned session binding. */
        [[nodiscard]] Result<void> ValidatePreparedColor(const Render::RenderTextureDescriptor &texture) const;
        /** @brief Enumerates actual native images and creates their retained views before any import. */
        [[nodiscard]] Result<void> EnumerateViews(const NativeSwapchainRequest &request, std::uint32_t count,
                                                  const IOpenXRSwapchainImageEnumeration &enumeration);
        struct Source;
        Render::RenderFrontend *frontend_;
        IOpenXRGraphicsBinding *graphics_;
        const XrGraphicsBindingVulkanKHR *binding_;
        Render::RenderQueueId queue_;
        OpenXRSwapchain *owner_{};
        Render::Detail::VulkanExternalViewDispatch views_;

        std::array<std::shared_ptr<Source>, 64> sources_;
        std::uint32_t count_{};
        Render::RenderTextureHandle imported_;
        bool retirementConfirmed_{};
        std::uint32_t importedIndex_{};
    };
}  // namespace Horo::XR::OpenXRInternal
