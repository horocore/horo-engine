#include "Horo/Editor/EditorDataBus.h"
#include "Horo/Editor/EditorGuiContext.h"
#include "Horo/Editor/EditorSettingsService.h"
#include "Horo/Editor/Localization/LocalizationService.h"
#include "Horo/Editor/SourceEditingCommands.h"
#include "Horo/Editor/WorkspaceDocumentTab.h"
#include "Horo/Foundation/DataBus.h"
#include "editor/language/LanguageResult.h"
#include "editor/screens/workspace/source/SourceDocumentView.h"
#include "editor/screens/workspace/source/SourceWorkspacePresentation.h"
#include "editor/source_editor/SourceEditorSession.h"
#include "helpers/editor_ui/SourceEditorWidgetFixture.h"

#include <array>
#include <catch2/catch_test_macros.hpp>
#include <memory>
#include <optional>
#include <variant>

namespace {
    using namespace Horo;
    using namespace Horo::Editor;

    /** @brief Renders the detached view against a real source owner and immutable language results. */
    struct SourceViewFixture final {
        Horo::Editor::Tests::SourceEditorWidgetFixture owner;
        EngineDataBus engineEvents;
        EditorDataBus editorEvents;
        LocalizationService localization{LocaleTag{"en-US"}};
        ThemeContext theme{owner.gui.Fonts()};
        EditorSettingsSnapshot settings;
        EditorGuiContext context{engineEvents, editorEvents, localization, theme, settings};
        SourceEditorSession session;
        std::optional<Result<SourceEditingPublication>> editingResult;
        std::shared_ptr<const Language::LanguageSourceFocus> focus;
        std::shared_ptr<const Language::LanguageResult> diagnostics;
        const std::shared_ptr<const SourceLanguageCompletions> completions;
        const std::shared_ptr<const SourceLanguageReferences> references;
        const std::shared_ptr<const SourceLanguageSymbols> symbols;
        const std::shared_ptr<const SourceLanguageCodeActions> codeActions;

        SourceDocumentViewOutput Draw(const SourceDocumentSnapshot &source, const bool workspaceCommandPending = false) {
            const SourceDocumentViewFrame frame{
                .source = source,
                .editingResult = editingResult,
                .focus = focus,
                .diagnostics = diagnostics,
                .language = {.completions = completions,
                             .references = references,
                             .symbols = symbols,
                             .codeActions = codeActions,
                             .family = SourceLanguage::Cpp,
                             .configured = true},
                .instance = source.Identity().instance,
                .dirty = source.Dirty(),
            };
            owner.gui.BeginFrame();
            ImGui::SetNextWindowPos({0, 0});
            ImGui::SetNextWindowSize({700, 500});
            ImGui::Begin("Source document", nullptr, ImGuiWindowFlags_NoSavedSettings);
            auto output = DrawSourceDocumentView(session, frame, context, workspaceCommandPending);
            ImGui::End();
            owner.gui.EndFrame();
            return output;
        }
    };
}  // namespace

TEST_CASE("Source document presentation keeps exact language evidence and offers revision-fenced edits",
          "[editor][source][widget][presentation]") {
    SourceViewFixture fixture;
    const auto source = fixture.owner.Open("code.cpp", "alpha beta");
    const auto instance = source.Identity().instance;
    fixture.focus = std::make_shared<const Language::LanguageSourceFocus>(Language::LanguageSourceFocus{source, {6, 10}});
    fixture.diagnostics = std::make_shared<const Language::LanguageResult>(
        Language::LanguageResult{{SourceLanguageRequestKind::Diagnostics, source},
                                 Language::LanguageDiagnostics{{{{6, 10}, Language::LanguageSeverity::Warning, "warning"}}}});

    const auto idle = fixture.Draw(source);
    CHECK(std::holds_alternative<std::monostate>(idle.action));
    CHECK(idle.textInputOwned == true);
    REQUIRE(fixture.session.ReadSelection(source));
    CHECK(*fixture.session.ReadSelection(source) == SourceContextRange{6, 4});
    const auto *view = fixture.session.Acquire(instance);
    REQUIRE(view);
    const auto diagnosticCounts = view->CurrentDiagnostics(source);
    REQUIRE(diagnosticCounts);
    CHECK(diagnosticCounts->warnings == 1);

    ImGui::GetIO().AddInputCharactersUTF8("X");
    const auto typed = fixture.Draw(source, true);
    CHECK(typed.textInputOwned == true);
    const auto *edit = std::get_if<SourceEditingCommand>(&typed.action);
    REQUIRE(edit);
    const auto *submission = std::get_if<SourceEditSubmission>(edit);
    REQUIRE(submission);
    CHECK(submission->instance == instance);
    CHECK(submission->plan.revision == source.Revision());
    CHECK(submission->plan.before.viewId == view->widget.View().viewId);
    CHECK(source.IsCurrent());

    fixture.editingResult = SubmitSourceEditingCommand(fixture.owner.documents.Documents(), *edit);
    REQUIRE(fixture.editingResult->HasValue());
    const auto updated = fixture.editingResult->Value().snapshot;
    CHECK(updated.Text() == "alpha X");
    const auto published = fixture.Draw(updated);
    CHECK(std::holds_alternative<std::monostate>(published.action));
    CHECK_FALSE(view->CurrentDiagnostics(updated));
    CHECK_FALSE(fixture.session.ReadSelection(updated));
}

TEST_CASE("Focused Source presentation aligns only Source slots and distinguishes unavailable tabs",
          "[editor][source][widget][presentation]") {
    SourceViewFixture fixture;
    const auto first = fixture.owner.Open("first.cpp", "unavailable");
    const auto current = fixture.owner.Open("second.cpp", "alpha beta");
    const auto currentId = current.Identity().instance;
    const auto sceneId = DocumentInstanceId::Create(20).Value();
    const auto scenePath = SourceDocumentId::Parse("main.horo_scene").Value();
    std::array tabs{WorkspaceDocumentTab{.identity = first.Identity()},
                    WorkspaceDocumentTab{.identity = {{DocumentKind::Scene, scenePath}, sceneId}},
                    WorkspaceDocumentTab{.identity = current.Identity()}};
    SourceWorkspacePresentation presentation;
    presentation.documents = {SourceDocumentSnapshot{}, current};
    presentation.focus = std::make_shared<const Language::LanguageSourceFocus>(Language::LanguageSourceFocus{current, {6, 10}});

    const auto draw = [&](const DocumentInstanceId active) {
        fixture.owner.gui.BeginFrame();
        ImGui::SetNextWindowPos({0, 0});
        ImGui::SetNextWindowSize({700, 500});
        ImGui::Begin("Focused source document", nullptr, ImGuiWindowFlags_NoSavedSettings);
        auto output = DrawFocusedSourceDocument(fixture.session, tabs, active, presentation, fixture.context, false);
        ImGui::End();
        fixture.owner.gui.EndFrame();
        return output;
    };

    const auto activeSource = draw(currentId);
    REQUIRE(activeSource);
    CHECK(activeSource->textInputOwned == true);
    REQUIRE(fixture.session.ReadSelection(current));
    CHECK(*fixture.session.ReadSelection(current) == SourceContextRange{6, 4});
    CHECK_FALSE(fixture.session.NeedsFocus(currentId));

    presentation.focus.reset();
    SECTION("a scene tab releases source focus") {
        CHECK_FALSE(draw(sceneId));
    }
    SECTION("an unavailable source tab releases focus without accepting edits") {
        const auto unavailable = draw(first.Identity().instance);
        REQUIRE(unavailable);
        CHECK_FALSE(unavailable->textInputOwned);
        CHECK(std::holds_alternative<std::monostate>(unavailable->action));
    }
    SECTION("reordered source publications cannot edit another live document") {
        presentation.documents = {current, first};
        ImGui::GetIO().AddInputCharactersUTF8("X");
        const auto mismatched = draw(first.Identity().instance);
        REQUIRE(mismatched);
        CHECK_FALSE(mismatched->textInputOwned);
        CHECK(std::holds_alternative<std::monostate>(mismatched->action));
        presentation.documents = {first, current};
    }
    SECTION("a matching instance with a different source path is unavailable") {
        tabs.back().identity.key.source = SourceDocumentId::Parse("renamed.cpp").Value();
        const auto mismatched = draw(currentId);
        REQUIRE(mismatched);
        CHECK_FALSE(mismatched->textInputOwned);
        CHECK(std::holds_alternative<std::monostate>(mismatched->action));
        tabs.back().identity = current.Identity();
    }
    CHECK(fixture.session.NeedsFocus(currentId));
    const auto restored = draw(currentId);
    REQUIRE(restored);
    CHECK(restored->textInputOwned == true);
    CHECK(std::holds_alternative<std::monostate>(restored->action));
    REQUIRE(fixture.session.ReadSelection(current));
    CHECK(*fixture.session.ReadSelection(current) == SourceContextRange{6, 4});
}
