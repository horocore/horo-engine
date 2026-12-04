#pragma once

/** @file RenderResourceIdentity.h @brief Backend-neutral resource identifiers and generation-checked handles. */

#include <compare>
#include <cstdint>

namespace Horo::Render {
    /** @brief Process-local identity of one frontend resource-registry lifetime. */
    struct RenderResourceOwnerId {
        std::uint64_t value{0};

        [[nodiscard]] constexpr bool IsValid() const noexcept {
            return value != 0;
        }

        [[nodiscard]] constexpr auto operator<=>(const RenderResourceOwnerId &) const noexcept = default;
    };

    /** @brief Process-local semantic identity of one material-table entry. */
    struct MaterialRuntimeId {
        std::uint64_t value{0};

        /** @brief Reports whether the identity can name a material entry. @return True for a non-zero identity. */
        [[nodiscard]] constexpr bool IsValid() const noexcept {
            return value != 0;
        }

        [[nodiscard]] constexpr auto operator<=>(const MaterialRuntimeId &) const noexcept = default;
    };

    /** @brief Generation-safe identity of one resident buffer. */
    struct RenderBufferHandle {
        RenderResourceOwnerId owner;
        std::uint32_t slot{0};
        std::uint32_t generation{0};

        [[nodiscard]] constexpr bool IsValid() const noexcept {
            return owner.IsValid() && slot != 0 && generation != 0;
        }

        [[nodiscard]] constexpr auto operator<=>(const RenderBufferHandle &) const noexcept = default;
    };

    /** @brief Generation-safe identity of one immutable resident mesh. */
    struct RenderMeshHandle {
        RenderResourceOwnerId owner;
        std::uint32_t slot{0};
        std::uint32_t generation{0};

        [[nodiscard]] constexpr bool IsValid() const noexcept {
            return owner.IsValid() && slot != 0 && generation != 0;
        }

        [[nodiscard]] constexpr auto operator<=>(const RenderMeshHandle &) const noexcept = default;
    };

    /** @brief Generation-safe identity of one resident texture. */
    struct RenderTextureHandle {
        RenderResourceOwnerId owner;
        std::uint32_t slot{0};
        std::uint32_t generation{0};

        [[nodiscard]] constexpr bool IsValid() const noexcept {
            return owner.IsValid() && slot != 0 && generation != 0;
        }

        [[nodiscard]] constexpr auto operator<=>(const RenderTextureHandle &) const noexcept = default;
    };

    /** @brief Generation-safe identity of one resident texture view. */
    struct RenderTextureViewHandle {
        RenderResourceOwnerId owner;
        std::uint32_t slot{0};
        std::uint32_t generation{0};

        [[nodiscard]] constexpr bool IsValid() const noexcept {
            return owner.IsValid() && slot != 0 && generation != 0;
        }

        [[nodiscard]] constexpr auto operator<=>(const RenderTextureViewHandle &) const noexcept = default;
    };

    /** @brief Generation-safe identity of one resident sampler. */
    struct RenderSamplerHandle {
        RenderResourceOwnerId owner;
        std::uint32_t slot{0};
        std::uint32_t generation{0};

        [[nodiscard]] constexpr bool IsValid() const noexcept {
            return owner.IsValid() && slot != 0 && generation != 0;
        }

        [[nodiscard]] constexpr auto operator<=>(const RenderSamplerHandle &) const noexcept = default;
    };

    /** @brief Generation-safe identity of one resident shader module. */
    struct RenderShaderModuleHandle {
        RenderResourceOwnerId owner;
        std::uint32_t slot{0};
        std::uint32_t generation{0};

        [[nodiscard]] constexpr bool IsValid() const noexcept {
            return owner.IsValid() && slot != 0 && generation != 0;
        }

        [[nodiscard]] constexpr auto operator<=>(const RenderShaderModuleHandle &) const noexcept = default;
    };

    /** @brief Generation-safe identity of one resident pipeline. */
    struct RenderPipelineHandle {
        RenderResourceOwnerId owner;
        std::uint32_t slot{0};
        std::uint32_t generation{0};

        [[nodiscard]] constexpr bool IsValid() const noexcept {
            return owner.IsValid() && slot != 0 && generation != 0;
        }

        [[nodiscard]] constexpr auto operator<=>(const RenderPipelineHandle &) const noexcept = default;
    };

    /** @brief Generation-safe identity of one frontend-owned render target. */
    struct RenderTargetHandle {
        RenderResourceOwnerId owner;
        std::uint32_t slot{0};
        std::uint32_t generation{0};

        [[nodiscard]] constexpr bool IsValid() const noexcept {
            return owner.IsValid() && slot != 0 && generation != 0;
        }

        [[nodiscard]] constexpr auto operator<=>(const RenderTargetHandle &) const noexcept = default;
    };
}  // namespace Horo::Render
