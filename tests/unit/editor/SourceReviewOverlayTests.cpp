#include "Horo/Editor/EditorTheme.h"
#include "Horo/Editor/ProposedChangeSet.h"
#include "SourceEditorSession.h"
#include "SourceEditorTools.h"
#include "SourceReviewOverlay.h"
#include "editor/language/LanguageResult.h"
#include "helpers/editor_ui/SourceEditorWidgetFixture.h"

#include <array>
#include <catch2/catch_test_macros.hpp>
#include <catch2/generators/catch_generators.hpp>
#include <cmath>
#include <fstream>
#include <iterator>
#include <utility>

namespace {
    using namespace Horo;
    using namespace Horo::Editor;
    using namespace Horo::Editor::Proposals;
    using WidgetFixture = Horo::Editor::Tests::SourceEditorWidgetFixture;

    SourceReviewOverlay CaptureOverlay(const SourceDocumentSnapshot &source, const ProjectPolicy &policy, const ChangeSet &proposal) {
        const auto path = source.Identity().key.source;
        const std::array observations{SourcePathObservation{path, source}};
        const auto plan = PlanWorkspaceEdits(proposal, policy, observations);
        REQUIRE(plan.HasValue());
        const auto overlay = SourceReviewOverlay::Capture(proposal, plan.Value(), 0);
        REQUIRE(overlay.HasValue());
        CHECK(overlay.Value().Proposal() == proposal.Digest());
        return overlay.Value();
    }

    SourceReviewOverlay Overlay(const SourceDocumentSnapshot &source, std::vector<TextHunk> hunks) {
        const auto path = source.Identity().key.source;
        const auto policy = ProjectPolicy::Capture("workspace", 1, {{path, false}}).Value();
        const auto proposal = ChangeSet::Capture(policy, {"review",
                                                          1,
                                                          {"provider", "model", "request"},
                                                          {EditFile{FileBase::Capture(source).Value(), std::move(hunks)}}});
        REQUIRE(proposal.HasValue());
        return CaptureOverlay(source, policy, proposal.Value());
    }

    /** @brief Uses the unified parser and a read-only workspace plan for one native reviewed file. */
    SourceReviewOverlay UnifiedOverlay(const SourceDocumentSnapshot &source, const std::string_view patch) {
        const auto path = source.Identity().key.source;
        const auto policy = ProjectPolicy::Capture("workspace", 1, {{path, false}}).Value();
        const std::array sources{source};
        const auto proposal = DecodeUnifiedPatch(patch, policy, {"review", 1, {"provider", "model", "request"}}, sources);
        REQUIRE(proposal.HasValue());
        REQUIRE(proposal.Value().Files().size() == 1);
        const auto &edit = std::get<EditFile>(proposal.Value().Files().front());
        REQUIRE(edit.hunks.size() == 1);
        return CaptureOverlay(source, policy, proposal.Value());
    }

    bool DrawsColor(const ImVec4 color) {
        constexpr float channelTolerance = 1.1F / 255.0F;
        const auto *data = ImGui::GetDrawData();
        for (const auto *drawList : data->CmdLists)
            for (const auto &vertex : drawList->VtxBuffer) {
                const auto actual = ImGui::ColorConvertU32ToFloat4(vertex.col);
                if (std::abs(actual.x - color.x) <= channelTolerance && std::abs(actual.y - color.y) <= channelTolerance &&
                    std::abs(actual.z - color.z) <= channelTolerance && actual.w > 0)
                    return true;
            }
        return false;
    }
}  // namespace

TEST_CASE("Inline unified review leaves context between changes unmarked and independently reachable", "[editor][source][review]") {
    WidgetFixture fixture;
    constexpr std::string_view original = "first = 1;\nuntouched = 9;\nsecond = 2;\n";
    const auto source = fixture.Open("code.cpp", original);
    const auto instance = source.Identity().instance;
    constexpr std::string_view patch = "--- a/code.cpp\n+++ b/code.cpp\n@@ -1,3 +1,3 @@\n"
                                       "-first = 1;\n+first = 3;\n untouched = 9;\n-second = 2;\n+second = 4;\n";
    const auto overlay = UnifiedOverlay(source, patch);

    constexpr auto firstOffset = original.find('1');
    constexpr auto secondOffset = original.find('2');
    const auto changes = overlay.Changes();
    REQUIRE(changes.size() == 2);
    CHECK(changes[0].begin == firstOffset);
    CHECK(changes[0].end == firstOffset + 1);
    CHECK(changes[0].description == "- 1\n+ 3");
    CHECK(changes[1].begin == secondOffset);
    CHECK(changes[1].end == secondOffset + 1);
    CHECK(changes[1].description == "- 2\n+ 4");

    fixture.first.Publish(source);
    REQUIRE(fixture.first.PresentReview(overlay));
    REQUIRE(fixture.first.NavigateReview(true));
    CHECK(fixture.first.Selection().caret == firstOffset);
    REQUIRE(fixture.first.NavigateReview(true));
    CHECK(fixture.first.Selection().caret == secondOffset);
    CHECK_FALSE(fixture.Frame(fixture.first));
    CHECK_FALSE(fixture.Frame(fixture.first));
    CHECK(DrawsColor(Theme::GetActiveTokens().colors.actionPrimary));
    CHECK(fixture.documents.Documents().Snapshot(instance).Value().SharesStateWith(source));
    CHECK(fixture.documents.Documents().History(instance).Value().undoEntries == 0);
    std::ifstream disk(fixture.directory.Path() / "code.cpp", std::ios::binary);
    REQUIRE(disk.good());
    CHECK((std::string{std::istreambuf_iterator<char>{disk}, {}} == original));
}

TEST_CASE("Inline unified review aligns inserted and removed lines across exact mixed-ending context", "[editor][source][review]") {
    WidgetFixture fixture;
    constexpr std::string_view original = "start;\r\nkept = 9;\nremove = 2;\r\nend;\n";
    const auto source = fixture.Open("code.cpp", original);
    constexpr std::string_view patch = "--- a/code.cpp\n+++ b/code.cpp\n@@ -1,4 +1,4 @@\n"
                                       " start;\r\n+added = 4;\r\n kept = 9;\n-remove = 2;\r\n end;\n";
    const auto overlay = UnifiedOverlay(source, patch);
    const auto changes = overlay.Changes();
    REQUIRE(changes.size() == 2);
    constexpr auto insertion = original.find("kept");
    constexpr auto removal = original.find("remove");
    CHECK(changes[0].kind == SourceReviewKind::Added);
    CHECK(changes[0].begin == insertion);
    CHECK(changes[0].end == insertion);
    CHECK(changes[0].description == "+ added = 4;…");
    CHECK(changes[1].kind == SourceReviewKind::Removed);
    CHECK(changes[1].begin == removal);
    CHECK(changes[1].end == original.find("end;"));
    CHECK(changes[1].description == "- remove = 2;…");
    fixture.first.Publish(source);
    REQUIRE(fixture.first.PresentReview(overlay));
    REQUIRE(fixture.first.NavigateReview(true));
    CHECK(fixture.first.Selection().caret == insertion);
    REQUIRE(fixture.first.NavigateReview(true));
    CHECK(fixture.first.Selection().caret == removal);
    CHECK_FALSE(fixture.Frame(fixture.first));
    CHECK(fixture.documents.Documents().Snapshot(source.Identity().instance).Value().SharesStateWith(source));
}

TEST_CASE("Large unchanged file context does not hide independently navigable inline changes", "[editor][source][review]") {
    WidgetFixture fixture;
    std::string prefix, suffix;
    SECTION("leading mixed line endings") {
        for (std::size_t line = 0; line < Limits{}.maximumHunksPerFile; ++line)
            prefix += "unchanged\r\ncontext\n";
    }
    SECTION("trailing mixed line endings") {
        for (std::size_t line = 0; line < Limits{}.maximumHunksPerFile; ++line)
            suffix += "unchanged\ncontext\r\n";
    }
    const auto original = prefix + "left = 1;\r\nkeep this line\nright = 2;\r\n" + suffix;
    const auto replacement = prefix + "left = 3;\r\nkeep this line\nright = 4;\r\n" + suffix;
    const auto source = fixture.Open("code.cpp", original);
    const auto overlay = Overlay(source, {{0, original, replacement}});
    const auto changes = overlay.Changes();
    REQUIRE(changes.size() == 2);
    CHECK(changes[0].description == "- 1\n+ 3");
    CHECK(changes[1].description == "- 2\n+ 4");
    fixture.first.Publish(source);
    REQUIRE(fixture.first.PresentReview(overlay));
    for (const auto digit : {'1', '2'}) {
        REQUIRE(fixture.first.NavigateReview(true));
        CHECK(fixture.first.Selection().caret == original.find(digit));
    }
    CHECK(fixture.documents.Documents().Snapshot(source.Identity().instance).Value().SharesStateWith(source));
    CHECK(fixture.documents.Documents().History(source.Identity().instance).Value().undoEntries == 0);
}

TEST_CASE("Inline review keeps a coarse range when exact line alignment cannot be established", "[editor][source][review]") {
    WidgetFixture fixture;
    std::string original, replacement;
    SECTION("Repeated lines are ambiguous anchors") {
        original = "old first\nsame\nsame\nold last\n";
        replacement = "new first\nsame\nsame\nnew last\n";
    }
    SECTION("Reordered common lines cannot simultaneously be unchanged anchors") {
        original = "old first\nalpha\nbeta\nold last\n";
        replacement = "new first\nbeta\nalpha\nnew last\n";
    }
    SECTION("A hunk beyond the alignment budget falls back without dropping a change") {
        std::string context;
        for (std::size_t line = 0; line < Limits{}.maximumHunksPerFile; ++line)
            context += "context " + std::to_string(line) + '\n';
        original = "old first\n" + context + "old last\n";
        replacement = "new first\n" + context + "new last\n";
    }
    const auto source = fixture.Open("code.cpp", original);
    const auto overlay = Overlay(source, {{0, original, replacement}});
    const auto changes = overlay.Changes();
    REQUIRE(changes.size() == 1);
    CHECK(changes.front().begin == 0);
    CHECK(changes.front().end > original.rfind("old last"));
    CHECK(fixture.documents.Documents().Snapshot(source.Identity().instance).Value().SharesStateWith(source));
}

TEST_CASE("Source review shows and navigates only changed bytes in the editing surface", "[editor][source][review]") {
    WidgetFixture fixture;
    const auto source = fixture.Open("code.cpp", "alpha\r\nbeta\r\ngamma\r\n");
    const auto overlay = Overlay(source, {{0, "alpha", "alpha!"}, {7, "beta", ""}, {13, "gamma", "Gamma"}});
    const auto changes = overlay.Changes();
    REQUIRE(changes.size() == 3);
    CHECK(changes[0].kind == SourceReviewKind::Added);
    CHECK(changes[0].begin == 5);
    CHECK(changes[0].description == "+ !");
    CHECK(changes[1].kind == SourceReviewKind::Removed);
    CHECK(changes[1].description == "- beta");
    CHECK(changes[2].kind == SourceReviewKind::Modified);
    CHECK(changes[2].description == "- g\n+ G");
    fixture.first.Publish(source);
    REQUIRE(fixture.first.PresentReview(overlay));
    REQUIRE(fixture.first.NavigateReview(true));
    CHECK(fixture.first.Selection().caret == 5);
    REQUIRE(fixture.first.NavigateReview(false));
    CHECK(fixture.first.Selection().caret == 13);
    CHECK_FALSE(fixture.Frame(fixture.first, true, 2));
    CHECK_FALSE(fixture.Frame(fixture.first, true, 2));
    const auto &colors = Theme::GetActiveTokens().colors;
    CHECK(DrawsColor(colors.statusOk));
    CHECK(DrawsColor(colors.statusError));
    CHECK(DrawsColor(colors.actionPrimary));
    CHECK(fixture.documents.Documents().Snapshot(source.Identity().instance).Value().SharesStateWith(source));
}

TEST_CASE("Inline review preserves complete line endings in markers and keyboard readouts", "[editor][source][review][keyboard]") {
    WidgetFixture fixture;
    const auto source = fixture.Open("code.cpp", "a\r\nb\nc\r\n");
    const auto overlay = Overlay(source, {{1, "\r\n", "\n"}, {4, "\n", "\r\n"}, {6, "\r\n", "\r"}});
    const auto changes = overlay.Changes();
    REQUIRE(changes.size() == 3);
    fixture.first.Publish(source);
    REQUIRE(fixture.first.PresentReview(overlay));
    const auto check = [&](const std::size_t index, const std::size_t begin, const std::size_t end, const std::string_view description) {
        CHECK(changes[index].kind == SourceReviewKind::Modified);
        CHECK(changes[index].begin == begin);
        CHECK(changes[index].end == end);
        REQUIRE(fixture.first.NavigateReview(true));
        CHECK(fixture.first.Selection().caret == begin);
        CHECK(fixture.first.ReviewReadout() == description);
    };
    check(0, 1, 3, "- \\r\\n\n+ \\n");
    check(1, 4, 5, "- \\n\n+ \\r\\n");
    check(2, 6, 8, "- \\r\\n\n+ \\r");
    CHECK(fixture.documents.Documents().Snapshot(source.Identity().instance).Value().SharesStateWith(source));
}

TEST_CASE("Inline review distinguishes control bytes from literal source escapes", "[editor][source][review]") {
    WidgetFixture fixture;
    const auto source = fixture.Open("code.cpp", "a\nb\tvalue");
    const auto overlay = Overlay(source, {{1, "\n", R"(\n)"}, {3, "\t", R"(\t)"}});
    const auto changes = overlay.Changes();
    REQUIRE(changes.size() == 2);
    CHECK(changes[0].description == "- \\n\n+ \\\\n");
    CHECK(changes[1].description == "- \\t\n+ \\\\t");
}

TEST_CASE("Inline review navigates adjacent changes that trim to the same caret", "[editor][source][review][keyboard]") {
    WidgetFixture fixture;
    const auto source = fixture.Open("code.cpp", "foobar = 1;");
    const auto overlay = Overlay(source, {{0, "foo", "foo!"}, {3, "bar", "BAR"}, {9, "1", "2"}});
    const auto changes = overlay.Changes();
    REQUIRE(changes.size() == 3);
    REQUIRE(changes[0].begin == changes[1].begin);
    fixture.first.Publish(source);
    REQUIRE(fixture.first.PresentReview(overlay));

    const auto navigate = [&](bool forward, std::size_t index) {
        REQUIRE(fixture.first.NavigateReview(forward));
        CHECK(fixture.first.Selection().caret == changes[index].begin);
        CHECK(fixture.first.ReviewReadout() == changes[index].description);
    };
    navigate(true, 0);
    navigate(true, 1);
    navigate(true, 2);
    navigate(true, 0);
    navigate(false, 2);
    navigate(false, 1);
    navigate(false, 0);
    REQUIRE(fixture.first.Select({8, 8}));
    navigate(false, 1);
    const auto instance = source.Identity().instance;
    CHECK(fixture.documents.Documents().Snapshot(instance).Value().SharesStateWith(source));
    CHECK(fixture.documents.Documents().History(instance).Value().undoEntries == 0);
}

TEST_CASE("Queued inline review toolbar input does not act on a replacement proposal", "[editor][source][review]") {
    const bool dismiss = GENERATE(false, true);
    CAPTURE(dismiss);
    WidgetFixture fixture;
    constexpr std::string_view original = "first = 1;\nsecond = 2;\nthird = 3;\n";
    const auto source = fixture.Open("code.cpp", original);
    const auto instance = source.Identity().instance;
    constexpr auto firstOffset = original.find('1');
    constexpr auto secondOffset = original.find('2');
    constexpr auto thirdOffset = original.find('3');
    const auto first = std::make_shared<const SourceReviewOverlay>(Overlay(source, {{firstOffset, "1", "4"}}));
    const auto replacement =
        std::make_shared<const SourceReviewOverlay>(Overlay(source, {{secondOffset, "2", "5"}, {thirdOffset, "3", "6"}}));
    REQUIRE(first->Proposal() != replacement->Proposal());
    SourceEditorSession session;
    auto *view = session.Acquire(instance);
    REQUIRE(view);
    REQUIRE(session.StageReview(first));
    view->Publish(source);
    REQUIRE(view->widget.ReviewStatus() == SourceReviewStatus::Ready);
    CHECK(view->widget.Selection().caret == firstOffset);

    EngineDataBus engineEvents;
    EditorDataBus editorEvents;
    LocalizationService locale{LocaleTag{"en-US"}};
    REQUIRE(locale.LoadCatalogFile(std::filesystem::path{HORO_PROJECT_SOURCE_DIR} / "assets/localization/editor/en-US.json"));
    REQUIRE(locale.Prepare(LocaleTag{"en-US"}));
    REQUIRE(locale.ActivatePrepared());
    const ThemeContext theme{Theme::Fonts{}};
    const EditorSettingsSnapshot settings;
    const EditorGuiContext context{engineEvents, editorEvents, locale, theme, settings};
    SourceEditorTools tools;
    auto &io = ImGui::GetIO();
    io.ConfigFlags |= ImGuiConfigFlags_NavEnableKeyboard;
    constexpr auto WindowName = "Review toolbar replacement";
    ImGuiID goTo{};
    ImGuiID currentReviewAction{};
    const auto &actionLabel = locale.Get("editor", dismiss ? "workspace.source_review.dismiss" : "workspace.source_review.next");
    bool focusWindow = true;
    const auto frame = [&] {
        fixture.gui.BeginFrame();
        ImGui::SetNextWindowSize({580, 500});
        if (std::exchange(focusWindow, false))
            ImGui::SetNextWindowFocus();
        ImGui::Begin(WindowName, nullptr, ImGuiWindowFlags_NoSavedSettings);
        const auto identity = view->widget.Identity().value;
        ImGui::PushID(static_cast<int>(identity >> 32U));
        ImGui::PushID(static_cast<int>(identity & 0xffffffffU));
        ImGui::PushID("workspace.source_edit.go_to");
        goTo = ImGui::GetID("##icon-button");
        ImGui::PopID();
        const auto revision = view->widget.ReviewPresentationRevision();
        ImGui::PushID(static_cast<int>(revision >> 32U));
        ImGui::PushID(static_cast<int>(revision & 0xffffffffU));
        currentReviewAction = ImGui::GetID(actionLabel.c_str());
        ImGui::PopID();
        ImGui::PopID();
        ImGui::PopID();
        ImGui::PopID();
        CHECK_FALSE(tools.Draw(view->widget, source, {}, {}, context));
        const auto available = ImGui::GetContentRegionAvail();
        CHECK_FALSE(view->widget.Draw({available.x, available.y, 1.0F, tools.TakeFocusRequest(), true}));
        ImGui::End();
        fixture.gui.EndFrame();
    };
    const auto press = [&](const ImGuiKey key) {
        io.AddKeyEvent(key, true);
        frame();
        io.AddKeyEvent(key, false);
        frame();
        frame();
    };
    const auto focusReviewAction = [&] {
        auto *window = ImGui::FindWindowByName(WindowName);
        REQUIRE(window);
        REQUIRE(goTo != 0);
        ImGui::ClearActiveID();
        ImGui::FocusWindow(window);
        frame();
        ImGui::SetNavCursorVisible(true);
        auto *imgui = ImGui::GetCurrentContext();
        for (int attempt = 0; attempt < 8 && imgui->NavId != goTo; ++attempt)
            press(ImGuiKey_Tab);
        REQUIRE(imgui->NavWindow == window);
        REQUIRE(imgui->NavId == goTo);
        REQUIRE(imgui->NavIdIsAlive);
        const int steps = dismiss ? 3 : 2;
        for (int step = 0; step < steps; ++step)
            press(ImGuiKey_Tab);
        REQUIRE(imgui->NavWindow == window);
        REQUIRE(imgui->NavIdIsAlive);
        REQUIRE(imgui->NavId != goTo);
        return imgui->NavId;
    };

    frame();
    const auto retiredAction = focusReviewAction();
    REQUIRE(retiredAction == currentReviewAction);
    view->Publish(source);
    frame();
    REQUIRE(ImGui::GetCurrentContext()->NavId == retiredAction);
    REQUIRE(ImGui::GetCurrentContext()->NavIdIsAlive);

    REQUIRE(session.StageReview(replacement));
    view->Publish(source);
    REQUIRE(view->widget.ReviewStatus() == SourceReviewStatus::Ready);
    REQUIRE(view->widget.Selection().caret == secondOffset);
    press(ImGuiKey_Enter);
    REQUIRE(view->widget.ReviewStatus() == SourceReviewStatus::Ready);
    REQUIRE(view->widget.Selection().caret == secondOffset);

    REQUIRE(currentReviewAction != retiredAction);
    auto *window = ImGui::FindWindowByName(WindowName);
    REQUIRE(window);
    ImGui::FocusWindow(window);
    ImGui::ActivateItemByID(currentReviewAction);
    frame();
    if (dismiss) {
        CHECK(view->widget.ReviewStatus() == SourceReviewStatus::None);
        CHECK(view->widget.Selection().caret == secondOffset);
    } else {
        CHECK(view->widget.ReviewStatus() == SourceReviewStatus::Ready);
        CHECK(view->widget.Selection().caret == thirdOffset);
    }
    const auto &documents = fixture.documents.Documents();
    CHECK(documents.Snapshot(instance).Value().SharesStateWith(source));
    CHECK(documents.History(instance).Value().undoEntries == 0);
}

TEST_CASE("Narrow source review keeps localized controls reachable by keyboard", "[editor][source][review]") {
    WidgetFixture fixture;
    const auto source = fixture.Open("code.cpp", "alpha\nbeta\n");
    fixture.first.Publish(source);
    REQUIRE(fixture.first.PresentReview(Overlay(source, {{0, "alpha", "Alpha"}, {6, "beta", "Beta"}})));

    EngineDataBus engineEvents;
    EditorDataBus editorEvents;
    LocalizationService locale{LocaleTag{"tr-TR"}};
    REQUIRE(locale.LoadCatalogFile(std::filesystem::path{HORO_PROJECT_SOURCE_DIR} / "assets/localization/editor/tr-TR.json"));
    REQUIRE(locale.Prepare(LocaleTag{"tr-TR"}));
    REQUIRE(locale.ActivatePrepared());
    const ThemeContext theme{Theme::Fonts{}};
    const EditorSettingsSnapshot settings;
    const EditorGuiContext context{engineEvents, editorEvents, locale, theme, settings};
    SourceEditorTools tools;

    auto &io = ImGui::GetIO();
    io.ConfigFlags |= ImGuiConfigFlags_NavEnableKeyboard;
    ImGuiID next{};
    bool focusWindow = true;
    const auto frame = [&] {
        fixture.gui.BeginFrame();
        ImGui::SetNextWindowSize({96, 500});
        if (std::exchange(focusWindow, false))
            ImGui::SetNextWindowFocus();
        ImGui::Begin("Narrow review", nullptr, ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoSavedSettings);
        ImGui::PushID(0);
        ImGui::PushID(static_cast<int>(fixture.first.Identity().value));
        const auto revision = fixture.first.ReviewPresentationRevision();
        ImGui::PushID(static_cast<int>(revision >> 32U));
        ImGui::PushID(static_cast<int>(revision & 0xffffffffU));
        next = ImGui::GetID(locale.Get("editor", "workspace.source_review.next").c_str());
        ImGui::PopID();
        ImGui::PopID();
        ImGui::PopID();
        ImGui::PopID();
        const float right = ImGui::GetCursorScreenPos().x + ImGui::GetContentRegionAvail().x;
        CHECK_FALSE(tools.Draw(fixture.first, source, {}, {}, context));
        if (fixture.first.ReviewStatus() == SourceReviewStatus::Ready)
            CHECK(ImGui::GetItemRectMax().x <= right);
        const auto available = ImGui::GetContentRegionAvail();
        CHECK_FALSE(fixture.first.Draw({available.x, available.y, 1.0F, tools.TakeFocusRequest(), true}));
        ImGui::End();
        fixture.gui.EndFrame();
    };
    const auto press = [&](const ImGuiKey key) {
        io.AddKeyEvent(key, true);
        frame();
        io.AddKeyEvent(key, false);
        frame();
    };
    frame();
    frame();
    for (int attempt = 0; attempt < 6 && ImGui::GetCurrentContext()->NavId != next; ++attempt)
        press(ImGuiKey_Tab);
    REQUIRE(ImGui::GetCurrentContext()->NavId == next);
    press(ImGuiKey_Enter);
    CHECK(fixture.first.Selection().caret == 6);
    REQUIRE(ImGui::GetCurrentContext()->NavId == next);
    press(ImGuiKey_Enter);
    CHECK(fixture.first.Selection().caret == 0);
    press(ImGuiKey_Tab);
    press(ImGuiKey_Enter);
    CHECK(fixture.first.ReviewStatus() == SourceReviewStatus::None);
    CHECK(source.IsCurrent());
}

TEST_CASE("A rename-only source review skips unavailable text navigation and keeps Dismiss reachable",
          "[editor][source][review][keyboard]") {
    const auto *language = GENERATE("en-US", "tr-TR");
    const bool renameOnly = GENERATE(false, true);
    CAPTURE(language, renameOnly);
    WidgetFixture fixture;
    constexpr std::string_view original = "alpha\nbeta\n";
    const auto source = fixture.Open("code.cpp", original);
    const auto instance = source.Identity().instance;
    SourceEditorSession session;
    auto *view = session.Acquire(instance);
    REQUIRE(view);
    view->Publish(source);
    constexpr SourceWidgetSelection initial{2, 2};
    REQUIRE(view->widget.Select(initial));
    const auto overlay = [&] {
        if (!renameOnly)
            return Overlay(source, {{0, "a", "A"}, {6, "b", "B"}});
        const auto path = source.Identity().key.source;
        const auto destination = SourceDocumentId::Parse("renamed.cpp").Value();
        const auto policy = ProjectPolicy::Capture("workspace", 1, {{path, false}, {destination, false}}).Value();
        const auto proposal = ChangeSet::Capture(policy, {"rename",
                                                          1,
                                                          {"provider", "model", "request"},
                                                          {RenameFile{FileBase::Capture(source).Value(), destination, {}}}});
        REQUIRE(proposal.HasValue());
        const std::array observed{SourcePathObservation{path, source}, SourcePathObservation{destination, SourcePathState::Absent}};
        const auto plan = PlanWorkspaceEdits(proposal.Value(), policy, observed);
        REQUIRE(plan.HasValue());
        auto captured = SourceReviewOverlay::Capture(proposal.Value(), plan.Value(), 0);
        REQUIRE(captured.HasValue());
        return std::move(captured).Value();
    }();
    CHECK(overlay.Changes().size() == (renameOnly ? 0 : 2));
    REQUIRE(session.StageReview(std::make_shared<const SourceReviewOverlay>(overlay)));
    view->Publish(source);
    REQUIRE(view->widget.ReviewStatus() == SourceReviewStatus::Ready);
    CHECK(view->widget.Selection().caret == (renameOnly ? initial.caret : 0));

    EngineDataBus engineEvents;
    EditorDataBus editorEvents;
    LocalizationService locale{LocaleTag{language}};
    const auto catalog = std::filesystem::path{HORO_PROJECT_SOURCE_DIR} / "assets/localization/editor" / (std::string{language} + ".json");
    REQUIRE(locale.LoadCatalogFile(catalog));
    REQUIRE(locale.Prepare(LocaleTag{language}));
    REQUIRE(locale.ActivatePrepared());
    const ThemeContext theme{fixture.gui.Fonts()};
    const EditorSettingsSnapshot settings;
    const EditorGuiContext context{engineEvents, editorEvents, locale, theme, settings};
    SourceEditorTools tools;
    auto &io = ImGui::GetIO();
    io.ConfigFlags |= ImGuiConfigFlags_NavEnableKeyboard;
    constexpr auto windowName = "Source review operation";
    constexpr std::array keys{"workspace.source_review.previous", "workspace.source_review.next", "workspace.source_review.dismiss"};
    std::array<ImGuiID, keys.size()> actions{};
    ImGuiID goTo{};
    bool focusWindow = true;
    const auto frame = [&](std::string *log = nullptr) {
        fixture.gui.BeginFrame();
        ImGui::SetNextWindowSize({580, 500});
        if (std::exchange(focusWindow, false))
            ImGui::SetNextWindowFocus();
        ImGui::Begin(windowName, nullptr, ImGuiWindowFlags_NoSavedSettings);
        const auto identity = view->widget.Identity().value;
        ImGui::PushID(static_cast<int>(identity >> 32U));
        ImGui::PushID(static_cast<int>(identity & 0xffffffffU));
        ImGui::PushID("workspace.source_edit.go_to");
        goTo = ImGui::GetID("##icon-button");
        ImGui::PopID();
        const auto revision = view->widget.ReviewPresentationRevision();
        ImGui::PushID(static_cast<int>(revision >> 32U));
        ImGui::PushID(static_cast<int>(revision & 0xffffffffU));
        for (std::size_t index = 0; index < keys.size(); ++index)
            actions[index] = ImGui::GetID(locale.Get("editor", keys[index]).c_str());
        ImGui::PopID();
        ImGui::PopID();
        ImGui::PopID();
        ImGui::PopID();
        if (log)
            ImGui::LogToBuffer();
        CHECK_FALSE(tools.Draw(view->widget, source, {}, {}, context));
        if (log) {
            *log = ImGui::GetCurrentContext()->LogBuffer.c_str();
            ImGui::LogFinish();
        }
        const auto available = ImGui::GetContentRegionAvail();
        CHECK_FALSE(view->widget.Draw({available.x, available.y, 1.0F, tools.TakeFocusRequest(), true}));
        ImGui::End();
        fixture.gui.EndFrame();
    };
    const auto press = [&](const ImGuiKey key) {
        io.AddKeyEvent(key, true);
        frame();
        io.AddKeyEvent(key, false);
        frame();
        frame();
    };
    frame();
    auto *window = ImGui::FindWindowByName(windowName);
    REQUIRE(window);
    ImGui::ClearActiveID();
    ImGui::FocusWindow(window);
    ImGui::SetNavCursorVisible(true);
    auto *imgui = ImGui::GetCurrentContext();
    for (int attempt = 0; attempt < 8 && imgui->NavId != goTo; ++attempt)
        press(ImGuiKey_Tab);
    REQUIRE(imgui->NavWindow == window);
    REQUIRE(imgui->NavId == goTo);
    REQUIRE(imgui->NavIdIsAlive);
    press(ImGuiKey_Tab);
    if (renameOnly) {
        CHECK(imgui->NavId == actions[2]);
        std::string log;
        frame(&log);
        const auto notice = std::string_view{language} == "tr-TR" ? "Bu öneri kaynak metnini değiştirmiyor."
                                                                  : "This proposal does not change the source text.";
        CHECK(log.find(notice) != std::string::npos);
        for (int attempt = 0; attempt < 2 && imgui->NavId != actions[2]; ++attempt)
            press(ImGuiKey_Tab);
        CHECK(view->widget.Selection() == initial);
    } else {
        CHECK(imgui->NavId == actions[0]);
        press(ImGuiKey_Tab);
        REQUIRE(imgui->NavId == actions[1]);
        press(ImGuiKey_Enter);
        CHECK(view->widget.Selection().caret == 6);
        press(ImGuiKey_Tab);
    }
    REQUIRE(imgui->NavWindow == window);
    REQUIRE(imgui->NavId == actions[2]);
    REQUIRE(imgui->NavIdIsAlive);
    press(ImGuiKey_Enter);
    CHECK(view->widget.ReviewStatus() == SourceReviewStatus::None);
    const auto &documents = fixture.documents.Documents();
    CHECK(documents.Snapshot(instance).Value().SharesStateWith(source));
    CHECK(documents.History(instance).Value().undoEntries == 0);
    CHECK_FALSE(std::filesystem::exists(fixture.directory.Path() / "renamed.cpp"));
    std::ifstream disk{fixture.directory.Path() / "code.cpp", std::ios::binary};
    CHECK(std::string(std::istreambuf_iterator<char>{disk}, {}) == original);
}

TEST_CASE("Source review is isolated by exact publication and retires after typing", "[editor][source][review]") {
    WidgetFixture fixture;
    const auto source = fixture.Open("code.cpp", "alpha");
    const auto other = fixture.Open("other.cpp", "alpha");
    const auto overlay = Overlay(source, {{0, "a", "A"}});
    const auto otherOverlay = Overlay(other, {{0, "a", "O"}});
    fixture.first.Publish(source);
    fixture.second.Publish(other);
    REQUIRE(fixture.first.PresentReview(overlay));
    REQUIRE(fixture.second.PresentReview(otherOverlay));
    CHECK_FALSE(fixture.first.PresentReview(otherOverlay));
    CHECK_FALSE(fixture.second.PresentReview(overlay));
    const std::array diagnostics{SourceWidgetDecoration{0, 1, SourceWidgetDecorationKind::Warning, "diagnostic"}};
    REQUIRE(fixture.first.Decorate(source.Revision(), diagnostics));
    CHECK_FALSE(fixture.Frame(fixture.first));
    CHECK_FALSE(fixture.Frame(fixture.first));
    CHECK(DrawsColor(Theme::GetActiveTokens().colors.statusWarn));
    ImGui::GetIO().AddInputCharactersUTF8("x");
    const auto request = fixture.Frame(fixture.first);
    REQUIRE(request);
    CHECK(fixture.first.ReviewStatus() == SourceReviewStatus::Conflicted);
    CHECK_FALSE(fixture.first.NavigateReview(true));
    const auto updated = fixture.Apply(*request);
    fixture.first.Publish(updated);
    CHECK(fixture.first.ReviewStatus() == SourceReviewStatus::Conflicted);
    CHECK_FALSE(fixture.first.PresentReview(overlay));
    CHECK(fixture.second.ReviewStatus() == SourceReviewStatus::Ready);
    fixture.first.ClearReview();
    CHECK(fixture.first.ReviewStatus() == SourceReviewStatus::None);
    CHECK(updated.Text() == "xalpha");
}

TEST_CASE("Keyboard Source review navigation exposes only the current hunk's literal text", "[editor][source][review][keyboard]") {
    WidgetFixture fixture;
    constexpr std::string_view original = "first = 1;\nsecond = 2;\n";
    constexpr auto firstOffset = original.find('1');
    constexpr auto secondOffset = original.find('2');
    const auto source = fixture.Open("code.cpp", original);
    const auto other = fixture.Open("other.cpp", original);
    const auto proposal =
        std::make_shared<const SourceReviewOverlay>(Overlay(source, {{firstOffset, "1", "##first%"}, {secondOffset, "2", "##second%"}}));
    const auto replacement = std::make_shared<const SourceReviewOverlay>(
        Overlay(source, {{firstOffset, "1", "##new-first%"}, {secondOffset, "2", "##new-second%"}}));
    const auto unrelated = std::make_shared<const SourceReviewOverlay>(
        Overlay(other, {{firstOffset, "1", "##other-first%"}, {secondOffset, "2", "##other-second%"}}));
    SourceEditorSession session;
    REQUIRE(session.StageReview(proposal));
    REQUIRE(session.StageReview(unrelated));
    const auto *visible = &source;

    EngineDataBus engineEvents;
    EditorDataBus editorEvents;
    LocalizationService locale{LocaleTag{"en-US"}};
    REQUIRE(locale.LoadCatalogFile(std::filesystem::path{HORO_PROJECT_SOURCE_DIR} / "assets/localization/editor/en-US.json"));
    REQUIRE(locale.Prepare(LocaleTag{"en-US"}));
    REQUIRE(locale.ActivatePrepared());
    const ThemeContext theme{fixture.gui.Fonts()};
    const EditorSettingsSnapshot settings;
    const EditorGuiContext context{engineEvents, editorEvents, locale, theme, settings};
    auto &io = ImGui::GetIO();
    io.ConfigFlags |= ImGuiConfigFlags_NavEnableKeyboard;
    constexpr auto windowName = "Keyboard source review";
    bool focusWindow = true;
    bool focusToolbar{};
    ImGuiID next{}, dismiss{};
    const auto frame = [&](std::string *log = nullptr) {
        const auto instance = visible->Identity().instance;
        auto *view = session.Acquire(instance);
        REQUIRE(view);
        view->Publish(*visible);
        fixture.gui.BeginFrame();
        ImGui::SetNextWindowSize({580, 500});
        if (std::exchange(focusWindow, false))
            ImGui::SetNextWindowFocus();
        ImGui::Begin(windowName, nullptr, ImGuiWindowFlags_NoSavedSettings);
        const auto identity = view->widget.Identity().value;
        const auto revision = view->widget.ReviewPresentationRevision();
        ImGui::PushID(static_cast<int>(identity >> 32U));
        ImGui::PushID(static_cast<int>(identity & 0xffffffffU));
        ImGui::PushID(static_cast<int>(revision >> 32U));
        ImGui::PushID(static_cast<int>(revision & 0xffffffffU));
        next = ImGui::GetID(locale.Get("editor", "workspace.source_review.next").c_str());
        dismiss = ImGui::GetID(locale.Get("editor", "workspace.source_review.dismiss").c_str());
        ImGui::PopID();
        ImGui::PopID();
        ImGui::PopID();
        ImGui::PopID();
        if (log)
            ImGui::LogToBuffer();
        if (std::exchange(focusToolbar, false))
            ImGui::SetKeyboardFocusHere();
        CHECK_FALSE(view->tools.Draw(view->widget, *visible, {}, {}, context));
        if (log) {
            *log = ImGui::GetCurrentContext()->LogBuffer.c_str();
            ImGui::LogFinish();
        }
        const auto available = ImGui::GetContentRegionAvail();
        const bool requested = view->tools.TakeFocusRequest();
        CHECK_FALSE(view->widget.Draw({available.x, available.y, 1.0F, session.NeedsFocus(instance) || requested, true}));
        session.Presented(instance);
        ImGui::End();
        fixture.gui.EndFrame();
    };
    const auto press = [&](const ImGuiKey key) {
        io.AddKeyEvent(key, true);
        frame();
        io.AddKeyEvent(key, false);
        frame();
        frame();
    };
    const auto focusNext = [&](const char *stage) {
        CAPTURE(stage);
        frame();
        auto *window = ImGui::FindWindowByName(windowName);
        REQUIRE(window);
        ImGui::ClearActiveID();
        ImGui::FocusWindow(window);
        focusToolbar = true;
        frame();
        frame();
        ImGui::SetNavCursorVisible(true);
        auto *imgui = ImGui::GetCurrentContext();
        REQUIRE(imgui->NavWindow == window);
        REQUIRE(imgui->NavIdIsAlive);
        REQUIRE(imgui->NavId != next);
        for (int attempt = 0; attempt < 8 && imgui->NavId != next; ++attempt)
            press(ImGuiKey_Tab);
        REQUIRE(imgui->NavWindow == window);
        REQUIRE(imgui->NavId == next);
        REQUIRE(imgui->NavIdIsAlive);
    };
    const auto drawnText = [&] {
        std::string log;
        frame(&log);
        return log;
    };
    const auto checkReadout = [&](const std::string_view removed, const std::string_view proposed) {
        const auto log = drawnText();
        CHECK(log.find(removed) != std::string::npos);
        CHECK(log.find(proposed) != std::string::npos);
    };

    focusNext("initial review");
    auto *view = session.Acquire(source.Identity().instance);
    REQUIRE(view);
    REQUIRE(view->widget.Selection().caret == firstOffset);
    const auto idle = drawnText();
    CHECK(idle.find("##first%") == std::string::npos);
    CHECK(idle.find("##second%") == std::string::npos);
    press(ImGuiKey_Enter);
    CHECK(view->widget.Selection().caret == secondOffset);
    checkReadout("- 2", "+ ##second%");
    CHECK(drawnText().find("##first%") == std::string::npos);
    press(ImGuiKey_Enter);
    CHECK(view->widget.Selection().caret == firstOffset);
    checkReadout("- 1", "+ ##first%");
    CHECK(drawnText().find("##second%") == std::string::npos);

    visible = &other;
    frame();
    CHECK(drawnText().find("##first%") == std::string::npos);
    focusNext("the other source view");
    press(ImGuiKey_Enter);
    checkReadout("- 2", "+ ##other-second%");
    CHECK(drawnText().find("##first%") == std::string::npos);
    visible = &source;
    frame();
    CHECK(drawnText().find("##other-second%") == std::string::npos);
    CHECK(drawnText().find("##first%") == std::string::npos);
    focusNext("return to the original source view");
    press(ImGuiKey_Enter);
    checkReadout("- 2", "+ ##second%");

    REQUIRE(session.StageReview(replacement));
    press(ImGuiKey_Enter);
    CHECK(view->widget.Selection().caret == firstOffset);
    const auto retired = drawnText();
    CHECK(retired.find("##second%") == std::string::npos);
    CHECK(retired.find("##new-second%") == std::string::npos);
    focusNext("the replacement review");
    press(ImGuiKey_Enter);
    CHECK(view->widget.Selection().caret == secondOffset);
    checkReadout("- 2", "+ ##new-second%");
    press(ImGuiKey_Tab);
    REQUIRE(ImGui::GetCurrentContext()->NavId == dismiss);
    CHECK(drawnText().find("##new-second%") == std::string::npos);
    press(ImGuiKey_Enter);
    CHECK(view->widget.ReviewStatus() == SourceReviewStatus::None);
    CHECK(drawnText().find("##new-second%") == std::string::npos);
    const auto &documents = fixture.documents.Documents();
    for (const auto &document : {source, other}) {
        const auto instance = document.Identity().instance;
        CHECK(documents.Snapshot(instance).Value().SharesStateWith(document));
        CHECK(documents.History(instance).Value().undoEntries == 0);
    }
}

TEST_CASE("Inline Source structural reviews identify the pending file operation and retire its summary",
          "[editor][source][review][structural]") {
    const auto *language = GENERATE("en-US", "tr-TR");
    enum class Operation {
        Delete,
        Rename,
        DeepRename
    };
    const auto kind = GENERATE(Operation::Delete, Operation::Rename, Operation::DeepRename);
    const bool rename = kind != Operation::Delete;
    const bool deep = kind == Operation::DeepRename;
    CAPTURE(language, rename, deep);
    const bool turkish = std::string_view{language} == "tr-TR";
    const float width = turkish || deep ? 185.0F : 420.0F;
    const auto *renameLabel = turkish ? "Önerilen yeni dosya yolu" : "Proposed rename destination";
    const auto *deleteLabel = turkish ? "Dosyanın silinmesi öneriliyor." : "This file is proposed for deletion.";
    std::string destinationPath = "src/";
    if (deep) {
        for (int level = 0; level < 48; ++level)
            destinationPath += "component/";
    }
    destinationPath += "ölçüm##%.cpp";
    const std::string_view original = rename ? "return 1\n" : "";
    WidgetFixture fixture;
    const auto source = fixture.Open("code.cpp", original);
    const auto instance = source.Identity().instance;
    const auto path = source.Identity().key.source;
    const auto destination = SourceDocumentId::Parse(destinationPath);
    REQUIRE(destination.HasValue());
    const auto policy = ProjectPolicy::Capture("workspace", 1, {{path, false}, {destination.Value(), false}});
    REQUIRE(policy.HasValue());
    const auto base = FileBase::Capture(source);
    REQUIRE(base.HasValue());
    FileOperation operation =
        rename ? FileOperation{RenameFile{base.Value(), destination.Value(), {}}} : FileOperation{DeleteFile{base.Value()}};
    const auto proposal = ChangeSet::Capture(policy.Value(), {"review", 1, {"provider", "model", "request"}, {std::move(operation)}});
    REQUIRE(proposal.HasValue());
    const std::array observed{SourcePathObservation{path, source}, SourcePathObservation{destination.Value(), SourcePathState::Absent}};
    const auto plan = PlanWorkspaceEdits(proposal.Value(), policy.Value(), observed);
    REQUIRE(plan.HasValue());
    auto overlay = SourceReviewOverlay::Capture(proposal.Value(), plan.Value(), 0);
    REQUIRE(overlay.HasValue());
    SourceEditorSession session;
    auto *view = session.Acquire(instance);
    REQUIRE(view);
    REQUIRE(session.StageReview(std::make_shared<const SourceReviewOverlay>(std::move(overlay).Value())));
    view->Publish(source);
    REQUIRE(view->widget.ReviewStatus() == SourceReviewStatus::Ready);

    EngineDataBus engineEvents;
    EditorDataBus editorEvents;
    LocalizationService locale{LocaleTag{language}};
    const auto catalog = std::filesystem::path{HORO_PROJECT_SOURCE_DIR} / "assets/localization/editor" / (std::string{language} + ".json");
    REQUIRE(locale.LoadCatalogFile(catalog));
    REQUIRE(locale.Prepare(LocaleTag{language}));
    REQUIRE(locale.ActivatePrepared());
    const ThemeContext theme{fixture.gui.Fonts()};
    const EditorSettingsSnapshot settings;
    const EditorGuiContext context{engineEvents, editorEvents, locale, theme, settings};
    const auto draw = [&] {
        fixture.gui.BeginFrame();
        ImGui::SetNextWindowSize({width, 500});
        ImGui::Begin("Inline structural review", nullptr, ImGuiWindowFlags_NoSavedSettings);
        ImGui::LogToBuffer();
        CHECK_FALSE(view->tools.Draw(view->widget, source, {}, {}, context));
        const std::string log{ImGui::GetCurrentContext()->LogBuffer.c_str()};
        ImGui::LogFinish();
        const auto available = ImGui::GetContentRegionAvail();
        if (deep)
            CHECK(available.y > ImGui::GetTextLineHeight() * 4);
        CHECK_FALSE(view->widget.Draw({available.x, available.y, 1.0F, view->tools.TakeFocusRequest(), true}));
        ImGui::End();
        fixture.gui.EndFrame();
        return log;
    };
    if (deep)
        draw();  // Settle the child scrollbar before checking the narrow layout.
    const auto structural = draw();
    CHECK(structural.find(locale.Get("editor", "workspace.source_review.dismiss")) != std::string::npos);
    CHECK((structural.find(renameLabel) != std::string::npos) == rename);
    CHECK((structural.find(destinationPath) != std::string::npos) == rename);
    CHECK((structural.find(deleteLabel) != std::string::npos) == !rename);
    if (!rename) {
        CHECK_FALSE(view->widget.HasReviewLocations());
        CHECK(structural.find(locale.Get("editor", "workspace.source_review.previous")) == std::string::npos);
        CHECK(structural.find(locale.Get("editor", "workspace.source_review.next")) == std::string::npos);
    }

    const auto replacement = std::make_shared<const SourceReviewOverlay>(Overlay(source, {{0, "", "-- added\n"}}));
    REQUIRE(session.StageReview(replacement));
    view->Publish(source);
    REQUIRE(view->widget.ReviewStatus() == SourceReviewStatus::Ready);
    const auto textOnly = draw();
    CHECK(textOnly.find(renameLabel) == std::string::npos);
    CHECK(textOnly.find(destinationPath) == std::string::npos);
    CHECK(textOnly.find(deleteLabel) == std::string::npos);
    const auto &documents = fixture.documents.Documents();
    CHECK(documents.Snapshot(instance).Value().SharesStateWith(source));
    CHECK(documents.History(instance).Value().undoEntries == 0);
    std::ifstream disk{fixture.directory.Path() / "code.cpp", std::ios::binary};
    CHECK(std::string(std::istreambuf_iterator<char>{disk}, {}) == original);
}

TEST_CASE("Source review retains language diagnostics only for its current source revision", "[editor][source][review]") {
    using enum Language::LanguageSeverity;
    WidgetFixture fixture;
    const auto source = fixture.Open("code.cpp", "alpha");
    const auto other = fixture.Open("other.cpp", "alpha");
    SourceEditorView view{SourceEditingViewId{10}};
    view.Publish(source);
    const auto overlay = Overlay(source, {{0, "a", "A"}});
    REQUIRE(view.widget.PresentReview(overlay));
    CHECK_FALSE(view.CurrentDiagnostics(source));

    const auto diagnostics = [](const SourceDocumentSnapshot &forSource) {
        return std::make_shared<const Language::LanguageResult>(
            Language::LanguageResult{.context = {.source = forSource},
                                     .payload = Language::LanguageDiagnostics{
                                         {{{0, 1}, Error, "error"}, {{1, 2}, Warning, "warning"}, {{2, 3}, Hint, "hint"}}}});
    };
    view.PublishDiagnostics(source, diagnostics(other));
    CHECK_FALSE(view.CurrentDiagnostics(source));

    view.PublishDiagnostics(source,
                            std::make_shared<const Language::LanguageResult>(
                                Language::LanguageResult{.context = {.source = source}, .payload = Language::LanguageDiagnostics{}}));
    const auto clean = view.CurrentDiagnostics(source);
    REQUIRE(clean);
    CHECK(clean->errors == 0);
    CHECK(clean->warnings == 0);

    const auto exact = diagnostics(source);
    view.PublishDiagnostics(source, exact);
    const auto counts = view.CurrentDiagnostics(source);
    REQUIRE(counts);
    CHECK(counts->errors == 1);
    CHECK(counts->warnings == 1);
    CHECK_FALSE(view.CurrentDiagnostics(other));
    CHECK(fixture.documents.Documents().Snapshot(source.Identity().instance).Value().SharesStateWith(source));

    const auto change = fixture.documents.Documents().Edit(source.Identity().instance, {source.Revision(), 0, 1, "b"});
    REQUIRE(change.HasValue());
    CHECK_FALSE(view.CurrentDiagnostics(source));
    view.Publish(change.Value());
    view.PublishDiagnostics(change.Value(), exact);
    CHECK_FALSE(view.CurrentDiagnostics(change.Value()));
    CHECK(view.widget.ReviewStatus() == SourceReviewStatus::Conflicted);
}

TEST_CASE("Source review clips long tooltips and marks an insertion in an empty document", "[editor][source][review]") {
    WidgetFixture fixture;
    const auto source = fixture.Open("code.cpp", "");
    std::string insertion(159, 'x');
    insertion += "ğ\nsecond line";
    const auto overlay = Overlay(source, {{0, "", std::move(insertion)}});
    REQUIRE(overlay.Changes().size() == 1);
    CHECK(overlay.Changes()[0].description == "+ " + std::string(159, 'x') + "…");
    fixture.first.Publish(source);
    REQUIRE(fixture.first.PresentReview(overlay));
    REQUIRE(fixture.first.NavigateReview(true));
    CHECK(fixture.first.Selection() == SourceWidgetSelection{});
    CHECK_FALSE(fixture.Frame(fixture.first));
    CHECK_FALSE(fixture.Frame(fixture.first));
    CHECK(DrawsColor(Theme::GetActiveTokens().colors.statusOk));
    CHECK(source.Text().empty());
}

TEST_CASE("Opening source review reveals the first exact change once", "[editor][source][review]") {
    WidgetFixture fixture;
    std::string prefix = "\xef\xbb\xbf";
    for (int line = 0; line < 100; ++line)
        prefix += "earlier line\r\n";
    const auto source = fixture.Open("code.cpp", prefix + "label ğ\r\n");
    const auto instance = source.Identity().instance;
    SourceEditorSession session;
    auto *view = session.Acquire(instance);
    REQUIRE(view);
    view->Publish(source);
    constexpr SourceWidgetSelection initial{3, 3};
    REQUIRE(view->widget.Select(initial));

    SECTION("opening a current review reveals the UTF-8 change beyond the visible lines") {
        const auto overlay = std::make_shared<const SourceReviewOverlay>(Overlay(source, {{prefix.size(), "label ğ", "label ş"}}));
        REQUIRE(session.StageReview(overlay));
        view->Publish(source);
        const auto position = prefix.size() + std::string_view{"label "}.size();
        CHECK(view->widget.Selection() == SourceWidgetSelection{position, position});
        CHECK_FALSE(fixture.Frame(view->widget, true, 2.0F));
        CHECK_FALSE(fixture.Frame(view->widget, true, 2.0F));
        CHECK(view->widget.View().scrollLines > 0);

        REQUIRE(view->widget.Select(initial));
        view->Publish(source);
        CHECK(view->widget.Selection() == initial);
        const auto &documents = fixture.documents.Documents();
        CHECK(documents.Snapshot(instance).Value().SharesStateWith(source));
        CHECK(documents.History(instance).Value().undoEntries == 0);
        CHECK(documents.History(instance).Value().redoEntries == 0);
    }

    SECTION("a queued review withdrawn by an authoritative revision leaves the restored caret alone") {
        const auto overlay = std::make_shared<const SourceReviewOverlay>(Overlay(source, {{prefix.size(), "label ğ", "label ş"}}));
        REQUIRE(session.StageReview(overlay));
        const auto changed = fixture.documents.Documents().Edit(instance, {source.Revision(), prefix.size(), 5, "value"});
        REQUIRE(changed.HasValue());
        view->Publish(changed.Value());
        CHECK(view->widget.ReviewStatus() == SourceReviewStatus::Conflicted);
        CHECK(view->widget.Selection() == initial);
        CHECK(fixture.documents.Documents().Snapshot(instance).Value().SharesStateWith(changed.Value()));
        CHECK(fixture.documents.Documents().History(instance).Value().undoEntries == 1);
    }

    SECTION("a rename without text changes leaves the caret and history alone") {
        const auto path = source.Identity().key.source;
        const auto destination = SourceDocumentId::Parse("renamed.cpp").Value();
        const auto policy = ProjectPolicy::Capture("workspace", 1, {{path, false}, {destination, false}}).Value();
        const auto proposal = ChangeSet::Capture(policy, {"rename",
                                                          1,
                                                          {"provider", "model", "request"},
                                                          {RenameFile{FileBase::Capture(source).Value(), destination, {}}}});
        REQUIRE(proposal.HasValue());
        const std::array observed{SourcePathObservation{path, source}, SourcePathObservation{destination, SourcePathState::Absent}};
        const auto plan = PlanWorkspaceEdits(proposal.Value(), policy, observed);
        REQUIRE(plan.HasValue());
        auto overlay = SourceReviewOverlay::Capture(proposal.Value(), plan.Value(), 0);
        REQUIRE(overlay.HasValue());
        REQUIRE(overlay.Value().Changes().empty());
        REQUIRE(session.StageReview(std::make_shared<const SourceReviewOverlay>(std::move(overlay).Value())));
        view->Publish(source);
        CHECK(view->widget.ReviewStatus() == SourceReviewStatus::Ready);
        CHECK(view->widget.Selection() == initial);
        CHECK(fixture.documents.Documents().History(instance).Value().undoEntries == 0);
        CHECK_FALSE(std::filesystem::exists(fixture.directory.Path() / "renamed.cpp"));
    }
}
