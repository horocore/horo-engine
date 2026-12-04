#pragma once

/** @file StartupScreenFactories.h @brief Composition entry points for the built-in project startup routes. */

namespace Horo::Editor {
    class ScreenRegistry;

    /** @brief Registers the built-in project selection screen.
     * @param registry Application-owned registry that will create the screen from its supplied services. */
    void RegisterWelcomeScreen(ScreenRegistry &registry);

    /** @brief Registers the built-in project creation screen.
     * @param registry Application-owned registry that will create the screen from its supplied services. */
    void RegisterProjectCreationScreen(ScreenRegistry &registry);

    /** @brief Registers the built-in project loading screen.
     * @param registry Application-owned registry that will create the screen from its supplied services. */
    void RegisterProjectLoadingScreen(ScreenRegistry &registry);
}  // namespace Horo::Editor
