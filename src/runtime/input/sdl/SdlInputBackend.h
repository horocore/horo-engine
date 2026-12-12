#pragma once

#include "Horo/Runtime/Input.h"

#include <SDL3/SDL.h>
#include <memory>

namespace Horo::Input {
    /** @brief Window-local candidate position in SDL logical coordinates. */
    struct SdlTextInputArea {
        int x{0};
        int y{0};
        int width{0};
        int height{0};
    };

    /** @brief SDL3 platform collector and baseline haptics adapter. Native types remain private to this target. */
    class SdlInputBackend final : public IGamepadHaptics {
    public:
        SdlInputBackend();
        ~SdlInputBackend() override;
        SdlInputBackend(const SdlInputBackend &) = delete;
        SdlInputBackend &operator=(const SdlInputBackend &) = delete;

        void BeginFrame(FrameNumber frame);
        /** @brief Requests controller gyro collection at the next BeginFrame boundary; disabled by default.
         * @param enabled Host-derived interest from validated effective bindings, never a player assignment.
         * @details The owner serializes this call with polling. Only focused, bound-window collection enables native sensors.
         * Focus loss, disablement and reconnect clear old samples; the next fresh native event must pass both clock fences.
         * Unsupported/native-failed devices remain explicit in their copied sample availability. No sensor fallback occurs.
         */
        void SetGamepadGyroscopeEnabled(bool enabled) noexcept;
        /** @brief Selects the exact window supplying keyboard, pointer, and text events.
         * @param windowId SDL window identity, or zero to detach the current window.
         * @details Changing the binding retires current focus and hover. A replacement needs its own native observations.
         */
        void BindWindow(SDL_WindowID windowId) noexcept;
        void ProcessEvent(const SDL_Event &event);
        void PollEvents();
        [[nodiscard]] const RawInputSnapshot &Commit();
        [[nodiscard]] RawInputCollector &Collector() noexcept;
        [[nodiscard]] IGamepadHaptics *Haptics() noexcept;
        /** @brief Installs one host-admitted optional package mapping through SDL's native mapping boundary.
         * @param mapping One bounded UTF-8 mapping record, with no newline or embedded NUL.
         * @return Success or a native validation diagnostic. Resulting device changes enter the ordinary event/snapshot path.
         * @pre The host owns package admission and serializes installation with event collection.
         */
        [[nodiscard]] Result<void> InstallGamepadMapping(std::string_view mapping);

        /** @brief Enables native text/IME for the focused bound window after positioning its candidate area.
         * @param window Exact bound window. @param area Positive candidate area in logical window coordinates.
         * @return False for an invalid target, an existing external session, or a native failure.
         * @details Focus loss, rebinding and shutdown release this adapter's session. Restart explicitly after focus returns.
         */
        [[nodiscard]] bool StartTextInput(SDL_Window *window, SdlTextInputArea area) const noexcept;
        /** @brief Positions the candidate area without changing a different host's active session.
         * @param window Exact focused bound window. @param area Positive candidate area in logical window coordinates.
         * @return True when SDL accepts the position for this owner.
         */
        [[nodiscard]] bool SetTextInputArea(SDL_Window *window, SdlTextInputArea area) const noexcept;
        /** @brief Ends this adapter's native text/IME session. @param window Bound window, or null for a no-op. */
        void StopTextInput(SDL_Window *window) const noexcept;

        [[nodiscard]] Result<void> PlayRumble(GamepadDeviceId id, RumbleEffect effect) override;

        [[nodiscard]] Result<void> Stop(GamepadDeviceId id) override;

    private:
        struct Impl;
        std::unique_ptr<Impl> impl_;
    };
}  // namespace Horo::Input
