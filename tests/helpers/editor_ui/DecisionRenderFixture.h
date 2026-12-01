#pragma once

#include "ComponentImGuiFixture.h"
#include "Horo/Editor/Localization/ILocalizationService.h"

#include <catch2/catch_test_macros.hpp>
#include <map>
#include <string>
#include <string_view>

namespace Horo::Editor::Tests {
    /** @brief Provides long graph labels and tracks which keys the render pass requests. */
    class DecisionRenderLabels final : public ILocalizationService {
    public:
        const std::string &Get(std::string_view, std::string_view key) const override {
            return labels_.try_emplace(std::string{key}, "Localized graph label " + std::string{key}).first->second;
        }

        void Clear() {
            labels_.clear();
        }

        bool Used(std::string_view key) const {
            return labels_.contains(std::string{key});
        }

    private:
        mutable std::map<std::string, std::string> labels_;
    };

    /** @brief Offscreen font atlas, theme, and localization for Decision surface rendering. */
    struct DecisionRenderFixture final {
        ImGuiTestContext imgui{{1024.0F, 768.0F}};
        DecisionRenderLabels labels;

        DecisionRenderFixture() {
            auto &io = *imgui.io;
            io.IniFilename = nullptr;
            io.BackendFlags |= ImGuiBackendFlags_RendererHasVtxOffset;
            REQUIRE(io.Fonts->IsBuilt());
            Theme::ApplyCurrentTheme();
        }
    };
}  // namespace Horo::Editor::Tests
