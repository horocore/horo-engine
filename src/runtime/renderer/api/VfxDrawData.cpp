#include "Horo/Runtime/Render/VfxDrawData.h"

#include "Horo/Runtime/Render/RenderGraphExecutionErrors.h"

#include <algorithm>
#include <cmath>

namespace Horo::Render {
    /** @copydoc VfxDrawView::IsValid */
    bool VfxDrawView::IsValid() const noexcept {
        if (static_cast<std::uint64_t>(depthWidth) * depthHeight != sceneDepth.size() || (depthWidth == 0) != (depthHeight == 0))
            return false;
        return Math::IsFinite(viewProjection) && Math::IsFinite(right) && Math::IsFinite(up) &&
               Math::NearlyEqual(Math::Length(right), 1.0F, 0.001F) && Math::NearlyEqual(Math::Length(up), 1.0F, 0.001F) &&
               Math::NearlyEqual(Math::Dot(right, up), 0.0F, 0.001F);
    }

    namespace {
        /** @brief Sample the projected particle centre without a synchronous GPU readback. */
        float SoftOpacity(const VfxDrawView &view, const Math::Mat4 &clip, float range) noexcept {
            const auto &m = clip.values;
            if (range == 0 || view.sceneDepth.empty() || m[15] <= 0)
                return 1;
            const double x = 0.5 + 0.5 * m[12] / m[15];
            const double y = 0.5 - 0.5 * m[13] / m[15];
            if (x < 0 || x >= 1 || y < 0 || y >= 1)
                return 1;
            const auto index =
                static_cast<std::size_t>(y * view.depthHeight) * view.depthWidth + static_cast<std::size_t>(x * view.depthWidth);
            const float depth = view.sceneDepth[index];
            if (!std::isfinite(depth))
                return 1;
            const float distance = depth - m[14] / m[15];
            return std::clamp((view.reverseDepth ? -distance : distance) / range, 0.0F, 1.0F);
        }

        /** @brief Encode planar UVs in the unused local Z column, preserving the reflected block extent. */
        bool PackAtlas(const VfxRenderInstance &instance, VfxPrimitiveTopology topology, VfxPackedDrawInstance &packed) noexcept {
            const auto columns = instance.atlasColumns;
            const auto rows = instance.atlasRows;
            if (columns == 1 && rows == 1)
                return true;
            if (topology == VfxPrimitiveTopology::InstancedMesh || columns == 0 || rows == 0 || columns > 256 || rows > 256 ||
                !std::isfinite(instance.lifetimeFraction) || instance.lifetimeFraction < 0 || instance.lifetimeFraction > 1)
                return false;
            const auto cells = static_cast<unsigned>(columns) * rows;
            const auto frame = std::min(cells - 1, static_cast<unsigned>(instance.lifetimeFraction * cells));
            packed.clipFromLocal[8] = 1.0F / columns;
            packed.clipFromLocal[9] = 1.0F / rows;
            packed.clipFromLocal[10] = static_cast<float>(frame % columns) / columns;
            packed.clipFromLocal[11] = static_cast<float>(frame / columns) / rows;
            return true;
        }
    }  // namespace

    /** @copydoc PackVfxDrawInstance */
    Result<VfxPackedDrawInstance> PackVfxDrawInstance(const VfxRenderInstance &instance, const VfxPrimitiveTopology topology,
                                                      const VfxDrawView &view) {
        using Packed = Result<VfxPackedDrawInstance>;
        if (!view.IsValid() || instance.particle == 0 || !Math::IsFinite(instance.position) || !Math::IsFinite(instance.size) ||
            instance.size.x < 0 || instance.size.y < 0 || !std::isfinite(instance.rotation))
            return Packed::Failure(MakeError(RenderGraphExecutionErrors::InvalidGraph));
        if (topology >= VfxPrimitiveTopology::Count)
            return Packed::Failure(MakeError(RenderGraphExecutionErrors::UnsupportedWorkload));
        const bool billboard = topology == VfxPrimitiveTopology::CameraFacingBillboard;
        const Math::Vec3 right = billboard ? view.right : Math::Vec3{1, 0, 0};
        const Math::Vec3 up = billboard ? view.up : Math::Vec3{0, 1, 0};
        const Math::Vec3 normal = billboard ? Math::Cross(right, up) : Math::Vec3{0, 0, 1};
        const float cosine = std::cos(instance.rotation);
        const float sine = std::sin(instance.rotation);
        Math::Vec3 x = (right * cosine + up * sine) * instance.size.x;
        Math::Vec3 y = (up * cosine - right * sine) * instance.size.y;
        if (topology == VfxPrimitiveTopology::RibbonStrip) {
            const float length = Math::Length(instance.ribbonAxis);
            if (!std::isfinite(length) || length <= Math::DefaultEpsilon)
                return Packed::Failure(MakeError(RenderGraphExecutionErrors::InvalidGraph));
            y = instance.ribbonAxis;
            const auto across = Math::Cross(y / length, Math::Cross(view.right, view.up));
            // An end-on strip has no projected direction. Keep its width finite in the camera basis.
            x = (Math::Length(across) > Math::DefaultEpsilon ? Math::Normalize(across) : view.right) * instance.size.x;
        }
        const auto &position = instance.position;
        const Math::Mat4 model{
            {x.x, x.y, x.z, 0, y.x, y.y, y.z, 0, normal.x, normal.y, normal.z, 0, position.x, position.y, position.z, 1}};
        const auto clip = Math::Multiply(view.viewProjection, model);
        if (!Math::IsFinite(clip))
            return Packed::Failure(MakeError(RenderGraphExecutionErrors::InvalidGraph));
        VfxPackedDrawInstance packed{.clipFromLocal = clip.values};
        constexpr float inverseByte = 1.0F / 255.0F;
        for (std::size_t channel = 0; channel < packed.linearColor.size(); ++channel)
            packed.linearColor[channel] = static_cast<float>((instance.packedColor >> (24U - 8U * channel)) & 0xffU) * inverseByte;
        if (!PackAtlas(instance, topology, packed) || !std::isfinite(instance.softDepthRange) || instance.softDepthRange < 0 ||
            instance.softDepthRange > 1)
            return Packed::Failure(MakeError(RenderGraphExecutionErrors::InvalidGraph));
        packed.linearColor[3] *= SoftOpacity(view, clip, instance.softDepthRange);
        return Packed::Success(packed);
    }
}  // namespace Horo::Render
