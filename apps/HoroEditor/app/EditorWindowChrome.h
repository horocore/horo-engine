#pragma once
/** @file EditorWindowChrome.h @brief Host-private native window decoration adapter; no native handles escape executable composition. */
#include <array>

struct SDL_Window;

namespace Horo::Editor {
    struct EditorWindowCaption;

    /** @brief Native decoration projection copied from the active editor theme. */
    struct EditorWindowColors {
        std::array<float, 3> surface;
        std::array<float, 3> text;
        bool operator==(const EditorWindowColors &) const = default;
    };

    /** @brief Main-thread cache for the native decoration surface; the SDL window remains borrowed. */
    class EditorWindowChrome final {
    public:
        /** @brief Detaches the main-thread hit test before the borrowed window is destroyed. */
        ~EditorWindowChrome();
        EditorWindowChrome() = default;
        EditorWindowChrome(const EditorWindowChrome &) = delete;
        EditorWindowChrome &operator=(const EditorWindowChrome &) = delete;

        /** @brief Synchronizes workspace caption state and consumes one window action.
         * @param window Primary SDL window. @param caption Main-thread workspace caption request.
         */
        void SyncCaption(SDL_Window &window, EditorWindowCaption &caption);

        /** @brief Applies a changed theme surface before GUI frame traversal.
         * @param window Live primary host window. @param colors Active theme surface and text in sRGB [0,1].
         */
        void Update(SDL_Window &window, const EditorWindowColors &colors);

    private:
        SDL_Window *customWindow_{};
        EditorWindowColors applied_{{-1, -1, -1}, {-1, -1, -1}};
    };

    /** @brief Applies owner-thread native decoration styling using only a borrowed SDL host window.
     * @param window Live primary host window. @param colors Normalized active theme surface and text.
     */
    void ApplyNativeEditorWindowChrome(SDL_Window &window, const EditorWindowColors &colors);
}  // namespace Horo::Editor
