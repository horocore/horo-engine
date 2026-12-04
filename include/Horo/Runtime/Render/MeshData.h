#pragma once

/**
 * @file MeshData.h
 * @brief CPU triangle-mesh data shared by procedural geometry and render extraction.
 */

#include "Horo/Math/SceneMath.h"

#include <algorithm>
#include <compare>
#include <cstddef>
#include <cstdint>
#include <vector>

namespace Horo::Render {
    /** @brief Vertex layout required by the current generic static-mesh render contract. */
    struct MeshVertex {
        Math::Vec3 position;
        Math::Vec3 normal;
        Math::Vec2 uv;

        [[nodiscard]] constexpr auto operator<=>(const MeshVertex &) const noexcept = default;
    };

    /** @brief Owning immutable-source payload produced before backend upload. */
    struct MeshData {
        std::vector<MeshVertex> vertices;
        std::vector<std::uint32_t> indices;
        Math::Aabb localBounds;

        /** @brief Reports whether this is finite indexed triangle data with valid index references. */
        [[nodiscard]] bool IsValid() const noexcept {
            if (vertices.empty() || indices.empty() || indices.size() % 3 != 0 || !localBounds.IsValid())
                return false;
            if (const bool verticesValid = std::ranges::all_of(vertices,
                                                               [](const MeshVertex &vertex) noexcept {
                return Math::IsFinite(vertex.position) && Math::IsFinite(vertex.normal) && Math::IsFinite(vertex.uv);
            });
                !verticesValid)
                return false;
            return std::ranges::all_of(indices, [vertexCount = vertices.size()](const std::uint32_t index) noexcept {
                return index < vertexCount;
            });
        }

        /** @brief Returns the CPU bytes represented by vertices and indices. */
        [[nodiscard]] std::size_t ByteSize() const noexcept {
            return vertices.size() * sizeof(MeshVertex) + indices.size() * sizeof(std::uint32_t);
        }
    };

    /** @brief Process-local immutable mesh identity; never serialized into authored scene data. */
    struct MeshResourceId {
        std::uint64_t value{0};

        [[nodiscard]] constexpr bool IsValid() const noexcept {
            return value != 0;
        }

        [[nodiscard]] constexpr auto operator<=>(const MeshResourceId &) const noexcept = default;
    };
}  // namespace Horo::Render
