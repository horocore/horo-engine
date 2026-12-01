#pragma once

#include "Horo/Editor/GuiScreenHost.h"

namespace Horo::Editor {
    class EditorPlaySaveRetirement;

    /** @brief Binds actual application-owned native modules and deferred Play saves to the screen lifecycle. */
    class GuiScreenHostGameplayRetirement final : public IGuiScreenHostRetirement {
    public:
        /**
         * @brief Adopts or creates the native module queue used by all workspace screens.
         * @param gameplayModules Shared application retirement queue, or empty to allocate the default owner.
         * @param playSaves Optional deferred application Play owner that outlives this adapter.
         */
        explicit GuiScreenHostGameplayRetirement(std::shared_ptr<Gameplay::GameModuleRetirementQueue> gameplayModules = {},
                                                 EditorPlaySaveRetirement *playSaves = nullptr);

        /** @copydoc IGuiScreenHostRetirement::GameplayModules */
        [[nodiscard]] std::shared_ptr<Gameplay::GameModuleRetirementQueue> GameplayModules() const noexcept override;
        /** @copydoc IGuiScreenHostRetirement::DrainModules */
        void DrainModules() override;
        /** @copydoc IGuiScreenHostRetirement::PollDeferred */
        void PollDeferred() override;
        /** @copydoc IGuiScreenHostRetirement::CloseModules */
        [[nodiscard]] Result<void> CloseModules() override;
        /** @copydoc IGuiScreenHostRetirement::Shutdown */
        void Shutdown() noexcept override;

    private:
        std::shared_ptr<Gameplay::GameModuleRetirementQueue> gameplayModules_;
        EditorPlaySaveRetirement *playSaves_;
    };
}  // namespace Horo::Editor
