#include "EditorWindowChrome.h"

#include "Horo/Editor/EditorGuiContext.h"

#include <utility>

#if defined(_WIN32)
#include <SDL3/SDL_events.h>
#include <SDL3/SDL_properties.h>
#include <SDL3/SDL_video.h>
#include <algorithm>
#include <cmath>
#include <dwmapi.h>
#include <windows.h>
#endif

namespace Horo::Editor {
#if defined(_WIN32)
    namespace {
        /** @brief SDL supplies client coordinates. Keep resize edges outside menu and transport hit targets. */
        SDL_HitTestResult SDLCALL CaptionHitTest(SDL_Window *window, const SDL_Point *point, void *data) {
            const auto &bar = *static_cast<const EditorWindowCaption *>(data);
            int width{}, height{};
            if (!SDL_GetWindowSize(window, &width, &height))
                return SDL_HITTEST_NORMAL;
            if (!bar.maximized) {
                constexpr int edge = 5;
                const bool left = point->x < edge;
                const bool right = point->x >= width - edge;
                if (point->y < edge)
                    return left ? SDL_HITTEST_RESIZE_TOPLEFT : right ? SDL_HITTEST_RESIZE_TOPRIGHT : SDL_HITTEST_RESIZE_TOP;
                if (point->y >= height - edge)
                    return left ? SDL_HITTEST_RESIZE_BOTTOMLEFT : right ? SDL_HITTEST_RESIZE_BOTTOMRIGHT : SDL_HITTEST_RESIZE_BOTTOM;
                if (left || right)
                    return left ? SDL_HITTEST_RESIZE_LEFT : SDL_HITTEST_RESIZE_RIGHT;
            }
            return point->y < bar.height && point->x >= bar.dragStart && point->x < bar.dragEnd ? SDL_HITTEST_DRAGGABLE
                                                                                                : SDL_HITTEST_NORMAL;
        }

        /** @brief Restores native chrome on routes with no workspace menu. */
        void RestoreCaption(SDL_Window *window) {
            SDL_SetWindowHitTest(window, nullptr, nullptr);
            SDL_SetWindowBordered(window, true);
        }
    }  // namespace
#endif

    /** @copydoc EditorWindowChrome::~EditorWindowChrome */
    EditorWindowChrome::~EditorWindowChrome() {
#if defined(_WIN32)
        if (customWindow_)
            RestoreCaption(customWindow_);
#endif
    }

    /** @copydoc EditorWindowChrome::SyncCaption */
    void EditorWindowChrome::SyncCaption(SDL_Window &window, EditorWindowCaption &caption) {
#if defined(_WIN32)
        const auto flags = SDL_GetWindowFlags(&window);
        caption.maximized = (flags & SDL_WINDOW_MAXIMIZED) != 0;
        if (caption.height <= 0) {
            if (customWindow_)
                RestoreCaption(std::exchange(customWindow_, nullptr));
            return;
        }
        if (!customWindow_ && SDL_SetWindowHitTest(&window, CaptionHitTest, &caption)) {
            if (SDL_SetWindowBordered(&window, false))
                customWindow_ = &window;
            else
                SDL_SetWindowHitTest(&window, nullptr, nullptr);
        }
        switch (std::exchange(caption.action, EditorWindowAction::None)) {
            case EditorWindowAction::Minimize:
                SDL_MinimizeWindow(&window);
                break;
            case EditorWindowAction::ToggleMaximize:
                if (caption.maximized)
                    SDL_RestoreWindow(&window);
                else
                    SDL_MaximizeWindow(&window);
                break;
            case EditorWindowAction::Close: {
                SDL_Event event{};
                event.type = SDL_EVENT_WINDOW_CLOSE_REQUESTED;
                event.window.windowID = SDL_GetWindowID(&window);
                SDL_PushEvent(&event);
                break;
            }
            case EditorWindowAction::None:
                break;
        }
#else
        static_cast<void>(window);
        static_cast<void>(caption);
#endif
    }

    /** @copydoc EditorWindowChrome::Update */
    void EditorWindowChrome::Update(SDL_Window &window, const EditorWindowColors &colors) {
        if (applied_ == colors)
            return;
        ApplyNativeEditorWindowChrome(window, colors);
        applied_ = colors;
    }

#if !defined(__APPLE__)
    /** @copydoc ApplyNativeEditorWindowChrome */
    void ApplyNativeEditorWindowChrome(SDL_Window &window, const EditorWindowColors &colors) {
#if defined(_WIN32)
        const auto &surface = colors.surface;
        const auto native =
            static_cast<HWND>(SDL_GetPointerProperty(SDL_GetWindowProperties(&window), SDL_PROP_WINDOW_WIN32_HWND_POINTER, nullptr));
        if (!native)
            return;
        const auto byte = [](const float value) {
            return static_cast<BYTE>(std::lround(std::clamp(value, 0.0F, 1.0F) * 255.0F));
        };
        const COLORREF caption = RGB(byte(surface[0]), byte(surface[1]), byte(surface[2]));
        const BOOL dark = surface[0] * 0.2126F + surface[1] * 0.7152F + surface[2] * 0.0722F < 0.5F;
        const COLORREF text = RGB(byte(colors.text[0]), byte(colors.text[1]), byte(colors.text[2]));
        // Unsupported decoration attributes on older Windows versions leave native defaults intact.
        static_cast<void>(DwmSetWindowAttribute(native, 20, &dark, sizeof(dark)));
        static_cast<void>(DwmSetWindowAttribute(native, 35, &caption, sizeof(caption)));
        static_cast<void>(DwmSetWindowAttribute(native, 36, &text, sizeof(text)));
#else
        // Linux window-manager decorations do not expose a portable per-window color API.
        static_cast<void>(window);
        static_cast<void>(colors);
#endif
    }
#endif
}  // namespace Horo::Editor
