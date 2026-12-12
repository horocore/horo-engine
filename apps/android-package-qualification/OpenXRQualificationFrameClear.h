#pragma once

/** @file OpenXRQualificationFrameClear.h @brief Renderer-owned stereo clear topology for OpenXR qualification. */

#include "Horo/Runtime/Render/RenderFrontend.h"
#include "RenderGraphTemplate.h"

namespace Horo::Render::Detail {
    struct RenderExternalTextureFacts;
}

namespace Horo::AndroidQualification {
    /** @brief One cold-prepared stereo clear topology whose binding is retained by the frontend's native completion lease. */
    class OpenXRQualificationClear final {
    public:
        /** @brief Prepares the graph for the exact cold allocation without importing a runtime image. */
        [[nodiscard]] static Result<OpenXRQualificationClear> Prepare(Render::RenderFrontend &renderer,
                                                                      const Render::Detail::RenderExternalTextureFacts &color);

        /** @brief Binds a fresh acquired texture and submits the whole stereo color clear on the selected graphics queue.
         * @return Actual admitted completion receipt or typed failure. An in-flight prior binding remains untouched.
         */
        [[nodiscard]] Result<Render::RenderCpuWait> Submit(std::uint64_t frame, Render::RenderTextureHandle texture);

    private:
        /** @brief Retains the validated graph, workload identities and matching selected renderer. */
        OpenXRQualificationClear(Render::RenderFrontend &renderer, Render::FramebufferExtent extent, Render::RenderGraphResourceId slot,
                                 Render::RenderGraphPassRef pass, Render::Detail::PreparedRenderGraphTemplate topology,
                                 std::uint64_t deviceIncarnation) noexcept;
        Render::RenderFrontend *renderer_;
        Render::FramebufferExtent extent_;
        Render::RenderGraphResourceId slot_;
        Render::RenderGraphPassRef pass_;
        Render::Detail::PreparedRenderGraphTemplate topology_;
        std::uint64_t deviceIncarnation_;
    };
}  // namespace Horo::AndroidQualification
