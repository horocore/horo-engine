#include "GuiScreenHostGameplayRetirement.h"

#include "EditorPlaySaveRetirement.h"
#include "Horo/Foundation/Logging/Logger.h"
#include "Horo/Gameplay/GameModuleRetirement.h"

#include <utility>

namespace Horo::Editor {
    /** @copydoc GuiScreenHostGameplayRetirement::GuiScreenHostGameplayRetirement */
    GuiScreenHostGameplayRetirement::GuiScreenHostGameplayRetirement(std::shared_ptr<Gameplay::GameModuleRetirementQueue> gameplayModules,
                                                                     EditorPlaySaveRetirement *playSaves)
        : gameplayModules_(gameplayModules ? std::move(gameplayModules) : std::make_shared<Gameplay::GameModuleRetirementQueue>()),
          playSaves_(playSaves) {}

    /** @copydoc GuiScreenHostGameplayRetirement::GameplayModules */
    std::shared_ptr<Gameplay::GameModuleRetirementQueue> GuiScreenHostGameplayRetirement::GameplayModules() const noexcept {
        return gameplayModules_;
    }

    /** @copydoc GuiScreenHostGameplayRetirement::DrainModules */
    void GuiScreenHostGameplayRetirement::DrainModules() {
        (void)gameplayModules_->Drain();
    }

    /** @copydoc GuiScreenHostGameplayRetirement::PollDeferred */
    void GuiScreenHostGameplayRetirement::PollDeferred() {
        if (playSaves_) {
            if (const auto result = playSaves_->Poll(); result.HasError())
                LOG_ERROR("editor.play.save", "Deferred Play retirement: %s", result.ErrorValue().message.c_str());
        }
    }

    /** @copydoc GuiScreenHostGameplayRetirement::CloseModules */
    Result<void> GuiScreenHostGameplayRetirement::CloseModules() {
        return gameplayModules_->Close();
    }

    /** @copydoc GuiScreenHostGameplayRetirement::Shutdown */
    void GuiScreenHostGameplayRetirement::Shutdown() noexcept {
        if (!playSaves_ || !playSaves_->HasPending())
            (void)gameplayModules_->Close();
    }
}  // namespace Horo::Editor
