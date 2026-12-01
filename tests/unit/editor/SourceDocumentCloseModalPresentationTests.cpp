#include "Horo/Editor/DesignSystem/DesignTokens.h"
#include "Horo/Editor/SourceDocumentErrors.h"
#include "editor/modals/source_document/SourceDocumentCloseModal.h"
#include "helpers/editor_ui/HeadlessEditorGuiFixture.h"

#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>
#include <memory>
#include <vector>

using namespace Horo;
using namespace Horo::Editor;

TEST_CASE("Source close forwards only save and discard for the live workspace", "[unit][editor][gui][source][documents]") {
    Tests::EditorGuiContextFixture gui;
    auto lifetime = std::make_shared<int>(0);
    std::vector<SourceCloseDecision> choices;
    SourceDocumentCloseModal modal{gui.context, lifetime, [&](const SourceCloseDecision decision) {
                                      choices.push_back(decision);
                                      return Result<bool>::Success(decision == SourceCloseDecision::Discard);
                                  },
                                  "script.lua"};
    CHECK(modal.Resolve(SourceCloseDecision::Cancel).Value());
    CHECK_FALSE(modal.Resolve(SourceCloseDecision::Save).Value());
    CHECK(modal.Resolve(SourceCloseDecision::Discard).Value());
    CHECK(choices == std::vector{SourceCloseDecision::Save, SourceCloseDecision::Discard});

    lifetime.reset();
    const auto stale = modal.Resolve(SourceCloseDecision::Save);
    REQUIRE(stale.HasError());
    CHECK(stale.ErrorValue().code.Value() == SourceDocumentErrors::Stale.code.Value());
    CHECK(modal.Resolve(SourceCloseDecision::Cancel).Value());
    CHECK(choices.size() == 2);
}

TEST_CASE("Source close footer uses one display scale for all choices", "[unit][editor][gui][source][documents]") {
    auto baseline = DesignSystem::DefaultDesignTokens();
    const float logical = SourceDocumentCloseModal::LogicalFooterHeight(baseline);
    DesignSystem::ApplyGlobalUiScale(baseline, 2.0F);
    CHECK(SourceDocumentCloseModal::LogicalFooterHeight(baseline) == Catch::Approx(logical));
}
