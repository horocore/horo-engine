#include "Horo/Editor/Localization/LocalizationService.h"
#include "Horo/Editor/PCGPreviewOverlay.h"
#include "Horo/Editor/PCGPreviewSnapshot.h"
#include "Horo/PCG/PCGCpuEvaluator.h"
#include "Horo/PCG/PCGPointGeneration.h"
#include "PCGCookedPlanTestFixtures.h"
#include "editor/screens/workspace/pcg/PCGPreviewWorkspace.h"
#include "editor/screens/workspace/pcg/preview/PCGPreviewView.h"
#include "editor_ui/HeadlessImGuiFixture.h"

#include <algorithm>
#include <array>
#include <catch2/catch_test_macros.hpp>
#include <catch2/generators/catch_generators.hpp>
#include <cmath>
#include <filesystem>
#include <imgui_internal.h>
#include <map>
#include <memory>
#include <string>
#include <string_view>
#include <utility>
#include <variant>

namespace Horo::Editor {
    namespace {
        /** @brief Generates real immutable preview geometry without a workspace or scheduler. */
        std::shared_ptr<const PCGPreviewOverlay> EvaluateSandboxGrid(const PCGPreviewInputs &sandbox) {
            using namespace PCG;
            using namespace CookedPlanFixtures;

            auto settings = EncodePCGPointGenerationSettings(PCGGridGenerationSettings{Id<SpatialElementId>(1)});
            REQUIRE(settings.HasValue());
            PCGGraphSourceData source;
            source.generation = {Id<GraphId>(1), Id<GraphRevision>(1)};
            source.nodes = {{Id<NodeId>(1),
                             PCGCpuNodeType(PCGCpuNodeKind::SnapshotGrid).Value(),
                             {1, 0},
                             {{Id<PinId>(1), PCGPinDirection::Output, PCGPinType::PointSet, PCGPinCardinality::Multiple, {}}},
                             std::move(settings).Value()}};
            const auto registry = Registry(false, &source).Snapshot();
            REQUIRE(registry.HasValue());
            const auto plan = Compile(Asset(source), registry.Value());
            REQUIRE(plan.HasValue());

            const std::array bounds{PCGPointOutputBound{0, Id<PinId>(1), sandbox.schema, sandbox.maximumPointsPerOutput}};
            auto limits = sandbox.evaluation;
            limits.grantedCapabilities = plan.Value().Catalog().Capabilities().granted;
            limits.world = Id<PCGWorldId>(1);
            auto candidate = EvaluatePCGCpu(plan.Value(), sandbox.spatial, bounds, {}, limits);
            INFO((candidate.HasError() ? candidate.ErrorValue().code.Value() : std::string_view{}));
            REQUIRE(candidate.HasValue());
            REQUIRE(candidate.Value().Outputs().size() == 1);
            CHECK(candidate.Value().Outputs().front().points->PointCount() == 256);
            return std::make_shared<const PCGPreviewOverlay>(PCGPreviewOverlay{.request = 1, .candidate = std::move(candidate).Value()});
        }

        /** @brief Records status localization without inspecting ImGui internals. */
        class PreviewLabels final : public ILocalizationService {
        public:
            const std::string &Get(std::string_view, std::string_view key) const override {
                return labels.try_emplace(std::string{key}, key).first->second;
            }

            mutable std::map<std::string, std::string> labels;
        };

        /** @brief Loads both shipped preview translations for locale transitions. */
        void LoadPreviewCatalogs(LocalizationService &localization) {
            const auto translations = std::filesystem::path{HORO_PROJECT_SOURCE_DIR} / "assets/localization/editor";
            for (const auto locale : {"en-US", "tr-TR"})
                REQUIRE(localization.LoadCatalogFile(translations / (std::string{locale} + ".json")));
        }

        /** @brief Renders one preview frame and returns the command requested by the user. */
        PCGPreviewAction DrawFrame(const Tests::HeadlessEditorGuiFixture &gui, const PCGPreviewSnapshot &preview,
                                   const Math::Aabb &region, const ILocalizationService &localization, float width,
                                   std::size_t maximumPoints) {
            gui.BeginFrame();
            ImGui::SetNextWindowPos({0, 0});
            ImGui::SetNextWindowSize({width, 450});
            ImGui::Begin("PCGPreview", nullptr, ImGuiWindowFlags_NoSavedSettings);
            const auto action = DrawPCGPreview(preview, region, maximumPoints, localization, gui.Fonts());
            ImGui::End();
            gui.EndFrame();
            return action;
        }

        /** @brief Draws through the production preview entry point and borrows geometry until the next frame. */
        const ImDrawData &DrawPreview(const Tests::HeadlessEditorGuiFixture &gui, const PCGPreviewSnapshot &preview,
                                      const Math::Aabb &region, const ILocalizationService &localization, float width,
                                      std::size_t maximumPoints) {
            for (int frame = 0; frame < 2; ++frame)
                CHECK(DrawFrame(gui, preview, region, localization, width, maximumPoints) == PCGPreviewAction::None);
            const auto *draw = ImGui::GetDrawData();
            REQUIRE(draw);
            return *draw;
        }
    }  // namespace

    TEST_CASE("PCG preview sandbox captures stable detached provider inputs", "[unit][editor][pcg][preview]") {
        const auto first = CreatePCGPreviewSandbox();
        const auto second = CreatePCGPreviewSandbox();
        REQUIRE(first.HasValue());
        REQUIRE(second.HasValue());
        const auto &sandbox = first.Value();
        CHECK(sandbox.spatial.Coverage() == PCG::PCGSpatialCoverage::Complete);
        REQUIRE(sandbox.spatial.Grids().size() == 1);
        REQUIRE(sandbox.spatial.Volumes().size() == 1);
        REQUIRE(sandbox.spatial.Surfaces().size() == 1);
        CHECK(sandbox.spatial.Grids().front().id.Value() == 1);
        const auto *box = std::get_if<PCG::PCGBoxVolume>(&sandbox.spatial.Volumes().front());
        REQUIRE(box);
        CHECK(box->id.Value() == 2);
        CHECK(sandbox.spatial.Surfaces().front().id.Value() == 3);
        CHECK(sandbox.evaluation.providerContent != Sha256Digest{});
        CHECK(sandbox.evaluation.providerContent == second.Value().evaluation.providerContent);
        CHECK(sandbox.evaluation.numericProfile != Sha256Digest{});
        CHECK(sandbox.evaluation.numericProfile == second.Value().evaluation.numericProfile);
        REQUIRE(sandbox.schema);
        CHECK(sandbox.schema->Find("pcg.density"));
        CHECK(sandbox.schema->Find("pcg.noise"));
    }

    TEST_CASE("PCG preview draws bounded finite geometry across themes, locales and widths", "[unit][editor][pcg][preview]") {
        const auto sandbox = CreatePCGPreviewSandbox();
        REQUIRE(sandbox.HasValue());
        const auto &region = sandbox.Value().spatial.Bounds();
        const PCGPreviewSnapshot preview{.phase = PCGPreviewPhase::Ready, .overlay = EvaluateSandboxGrid(sandbox.Value())};

        Tests::HeadlessEditorGuiFixture gui;
        ImGui::GetIO().IniFilename = nullptr;
        LocalizationService localization{LocaleTag{"en-US"}};
        LoadPreviewCatalogs(localization);

        const auto previousPreset = Theme::GetThemePreset();
        for (const auto preset : {Theme::Preset::HoroDark, Theme::Preset::Light}) {
            Theme::SetThemePreset(preset);
            Theme::ApplyCurrentTheme();
            CHECK(ImGui::GetStyle().Colors[ImGuiCol_Text].x == Theme::GetActiveTokens().colors.textPrimary.x);
            for (const auto locale : {"en-US", "tr-TR"}) {
                REQUIRE(localization.Prepare(LocaleTag{locale}));
                REQUIRE(localization.ActivatePrepared());
                for (const float width : {280.0F, 1000.0F}) {
                    CAPTURE(preset, locale, width);
                    const int baseline = DrawPreview(gui, preview, region, localization, width, 0).TotalVtxCount;
                    const auto &draw = DrawPreview(gui, preview, region, localization, width, 4);
                    const int bounded = draw.TotalVtxCount;
                    CHECK(bounded > baseline);
                    for (int list = 0; list < draw.CmdListsCount; ++list)
                        for (const auto &vertex : draw.CmdLists[list]->VtxBuffer) {
                            CHECK(std::isfinite(vertex.pos.x));
                            CHECK(std::isfinite(vertex.pos.y));
                        }
                    CHECK(DrawPreview(gui, preview, region, localization, width, 256).TotalVtxCount > bounded);
                }
            }
        }
        Theme::SetThemePreset(previousPreset);
    }

    TEST_CASE("PCG preview keeps keyboard focus across a locale switch", "[unit][editor][pcg][preview][keyboard]") {
        Tests::HeadlessEditorGuiFixture gui;
        auto &io = ImGui::GetIO();
        io.IniFilename = nullptr;
        io.ConfigFlags |= ImGuiConfigFlags_NavEnableKeyboard;
        LocalizationService localization{LocaleTag{"en-US"}};
        LoadPreviewCatalogs(localization);
        REQUIRE(localization.Prepare(LocaleTag{"en-US"}));
        REQUIRE(localization.ActivatePrepared());
        const PCGPreviewSnapshot preview{.phase = PCGPreviewPhase::Evaluating};
        const auto draw = [&] { return DrawFrame(gui, preview, {}, localization, 210, 0); };
        const auto down = [&] {
            io.AddKeyEvent(ImGuiKey_DownArrow, true);
            REQUIRE(draw() == PCGPreviewAction::None);
            io.AddKeyEvent(ImGuiKey_DownArrow, false);
            REQUIRE(draw() == PCGPreviewAction::None);
        };
        draw();
        draw();
        const auto *context = ImGui::GetCurrentContext();
        const auto card = std::ranges::find_if(context->Windows, [](const ImGuiWindow *window) {
            return window->Active && std::string_view{window->Name}.find("##pcg_preview") != std::string_view::npos;
        });
        REQUIRE(card != context->Windows.end());
        ImGui::FocusWindow(*card);
        draw();
        ImGui::SetNavCursorVisible(true);
        down();
        const auto expected = GENERATE(PCGPreviewAction::Refresh, PCGPreviewAction::Cancel);
        CAPTURE(expected);
        if (expected == PCGPreviewAction::Cancel)
            down();
        REQUIRE(context->NavIdIsAlive);
        const auto focused = context->NavId;
        REQUIRE(localization.Prepare(LocaleTag{"tr-TR"}));
        REQUIRE(localization.ActivatePrepared());
        CHECK(draw() == PCGPreviewAction::None);
        CHECK(context->NavId == focused);
        CHECK(context->NavIdIsAlive);
        io.AddKeyEvent(ImGuiKey_Space, true);
        CHECK(draw() == expected);
        io.AddKeyEvent(ImGuiKey_Space, false);
        CHECK(draw() == PCGPreviewAction::None);
    }

    TEST_CASE("PCG preview status preserves phase precedence over a retained overlay", "[unit][editor][pcg][preview]") {
        const auto sandbox = CreatePCGPreviewSandbox();
        REQUIRE(sandbox.HasValue());
        const auto overlay = EvaluateSandboxGrid(sandbox.Value());
        Tests::HeadlessEditorGuiFixture gui;
        ImGui::GetIO().IniFilename = nullptr;

        struct StatusCase final {
            PCGPreviewPhase phase;
            const char *withoutOverlay;
            const char *withOverlay;
        };

        const std::array cases{StatusCase{PCGPreviewPhase::Idle, "empty", "current"},
                               StatusCase{PCGPreviewPhase::Evaluating, "running", "running"},
                               StatusCase{PCGPreviewPhase::Ready, "empty", "current"},
                               StatusCase{PCGPreviewPhase::Failed, "failed", "failed"},
                               StatusCase{PCGPreviewPhase::Cancelled, "empty", "current"},
                               StatusCase{PCGPreviewPhase::Closed, "empty", "current"}};
        for (const auto &status : cases) {
            for (const bool retainOverlay : {false, true}) {
                CAPTURE(status.phase, retainOverlay);
                PreviewLabels labels;
                const PCGPreviewSnapshot preview{.phase = status.phase, .overlay = retainOverlay ? overlay : nullptr};
                DrawPreview(gui, preview, sandbox.Value().spatial.Bounds(), labels, 600, 4);
                const auto expected = std::string{"workspace.pcg.preview."} + (retainOverlay ? status.withOverlay : status.withoutOverlay);
                CHECK(labels.labels.contains(expected));
                for (const auto key : {"empty", "running", "current", "failed"}) {
                    const auto statusKey = std::string{"workspace.pcg.preview."} + key;
                    CHECK(labels.labels.contains(statusKey) == (statusKey == expected));
                }
            }
        }
    }
}  // namespace Horo::Editor
