#pragma once

#include "SdlInputBackend.h"

#include <catch2/catch_test_macros.hpp>

namespace Horo::Tests {
    /** @brief Process-local headless SDL video ownership; no native display or graphics context is required. */
    struct HiddenSdlVideo final {
        HiddenSdlVideo() {
            REQUIRE(SDL_SetHintWithPriority(SDL_HINT_VIDEO_DRIVER, "dummy", SDL_HINT_OVERRIDE));
            REQUIRE(SDL_InitSubSystem(SDL_INIT_VIDEO));
        }

        ~HiddenSdlVideo() {
            SDL_QuitSubSystem(SDL_INIT_VIDEO);
            SDL_ResetHint(SDL_HINT_VIDEO_DRIVER);
        }

        HiddenSdlVideo(const HiddenSdlVideo &) = delete;
        HiddenSdlVideo &operator=(const HiddenSdlVideo &) = delete;
    };

    /** @brief Delivers the window-state observation a synthetic SDL surface cannot query natively. */
    inline void SendSdlWindowEvent(Input::SdlInputBackend &backend, SDL_WindowID window, SDL_EventType type) {
        const SDL_Event event{.window = {.type = type, .windowID = window}};
        backend.ProcessEvent(event);
    }

    /** @brief Binds a synthetic surface and observes both keyboard and pointer focus. */
    inline void BindFocusedSdlTestWindow(Input::SdlInputBackend &backend, SDL_WindowID window) {
        backend.BindWindow(window);
        SendSdlWindowEvent(backend, window, SDL_EVENT_WINDOW_FOCUS_GAINED);
        SendSdlWindowEvent(backend, window, SDL_EVENT_WINDOW_MOUSE_ENTER);
    }
}  // namespace Horo::Tests
