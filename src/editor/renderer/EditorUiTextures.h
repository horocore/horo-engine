#pragma once

/** @file EditorUiTextures.h @brief Backend-neutral editor UI texture upload and release. */

#include "Horo/Foundation/Result.h"

#include <cstddef>
#include <cstdint>
#include <span>

namespace Horo::Editor {
    /** @brief Borrowed RGBA8 source pixels for one immutable editor UI texture upload. */
    struct EditorRgba8ImageView {
        std::uint32_t width{0};
        std::uint32_t height{0};
        std::span<const std::uint8_t> pixels{};

        /** @brief Returns true when the dimensions and tightly packed pixel payload agree. */
        [[nodiscard]] bool IsValid() const noexcept {
            return width > 0 && height > 0 && pixels.size() == static_cast<std::size_t>(width) * height * 4U;
        }
    };

    /** @brief Texture capability borrowed from the active GUI renderer on the editor UI thread. */
    class IEditorUiTextures {
    public:
        virtual ~IEditorUiTextures() = default;

        /** @brief Uploads immutable tightly packed RGBA8 pixels.
         * @param image Borrowed source valid for the duration of this call.
         * @return Texture identity or the backend's original error. */
        [[nodiscard]] virtual Result<std::uintptr_t> CreateTexture(const EditorRgba8ImageView &image) = 0;

        /** @brief Releases a texture previously created by this renderer. @param textureId Owned texture identity. */
        virtual void DestroyTexture(std::uintptr_t textureId) noexcept = 0;
    };
}  // namespace Horo::Editor
