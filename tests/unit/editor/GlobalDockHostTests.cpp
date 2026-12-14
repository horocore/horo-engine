#include "Horo/Editor/EditorDataBus.h"
#include "Horo/Editor/WorkspacePanelContext.h"
#include "editor/screens/workspace/panels/global_dock/GlobalDockPanel.h"

#include <catch2/catch_test_macros.hpp>

namespace {
    class TestPane final : public Horo::Editor::IGlobalDockPane {
    public:
        TestPane() : IGlobalDockPane(Horo::Editor::GuiLocalizationScope{"workspace.global_dock"}) {}

        [[nodiscard]] std::string_view Id() const noexcept override {
            return "test.dock";
        }

        [[nodiscard]] std::string_view LabelKey() const noexcept override {
            return "workspace.global_dock.tab.console";
        }

        void Attach(Horo::Editor::PanelContext &) override {
            ++attached;
        }

        void Detach() override {
            ++detached;
        }

        void Draw(const Horo::Editor::GlobalDockPaneDrawContext &) override {}

        unsigned attached{};
        unsigned detached{};
    };
}  // namespace

TEST_CASE("Global dock hosts an independently registered module pane", "[editor][dock]") {
    using namespace Horo::Editor;
    GlobalDockPanel dock("test.dock");
    auto pane = std::make_unique<TestPane>();
    auto &observed = *pane;
    REQUIRE(dock.RegisterPane(std::move(pane)));
    CHECK(dock.FindPane(observed.Id()) == &observed);
    CHECK(dock.FindPane("horo.global_dock.console") == nullptr);
    CHECK_FALSE(dock.RegisterPane(std::make_unique<TestPane>()));
    CHECK_FALSE(dock.ActivatePane("horo.global_dock.console"));
    CHECK(dock.ActivatePane(observed.Id()));
    CHECK(dock.ActivePaneId() == observed.Id());

    EditorDataBus events;
    PanelContext context{.dataBus = events};
    dock.OnAttach(context);
    CHECK(observed.attached == 1);
    dock.OnDetach();
    CHECK(observed.detached == 1);
}
