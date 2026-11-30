#pragma once

/**
 * @file Mesh.h
 * @brief Backend-neutral mesh upload descriptors and shared mesh data.
 */

#include "Horo/Runtime/Render/MeshData.h"
#include "Horo/Runtime/Render/RenderResourceDescriptors.h"

#include <cstdint>
#include <string_view>

namespace Horo::Render {
    /** @brief Backend-neutral index encoding for an immutable mesh. */
    enum class RenderIndexFormat : std::uint8_t {
        UInt16,
        UInt32,
    };

    /** @brief Backend-neutral primitive assembly supported by the baseline mesh contract. */
    enum class RenderPrimitiveTopology : std::uint8_t {
        Triangles,
    };

    /** @brief Immutable composite descriptor over exact resident buffer generations. */
    struct RenderMeshDescriptor {
        RenderBufferHandle vertexBuffer;
        RenderBufferHandle indexBuffer;
        std::uint32_t vertexStride{0};
        std::uint32_t vertexCount{0};
        RenderIndexFormat indexFormat{RenderIndexFormat::UInt32};
        std::uint32_t indexCount{0};
        RenderPrimitiveTopology topology{RenderPrimitiveTopology::Triangles};
        Math::Aabb localBounds;

        /** @brief Reports whether fields are structurally valid before dependency lookup. */
        [[nodiscard]] constexpr bool IsValid() const noexcept {
            const bool indexFormatValid = indexFormat == RenderIndexFormat::UInt16 || indexFormat == RenderIndexFormat::UInt32;
            return vertexBuffer.IsValid() && indexBuffer.IsValid() && vertexStride > 0 && vertexCount > 0 && indexCount > 0 &&
                   indexCount % 3 == 0 && indexFormatValid && topology == RenderPrimitiveTopology::Triangles && localBounds.IsValid();
        }
    };

    /** @brief Typed logical material binding resolved by extraction without exposing backend handles. */
    struct MaterialBindingId {
        std::string_view value;

        [[nodiscard]] constexpr bool IsValid() const noexcept {
            return !value.empty();
        }

        [[nodiscard]] constexpr auto operator<=>(const MaterialBindingId &) const noexcept = default;
    };

    inline constexpr MaterialBindingId CoreDefaultMaterial{"core.materials.default"};
}  // namespace Horo::Render
