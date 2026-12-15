#include "../../helpers/editor_ui/HeadlessEditorGuiFixture.h"
#include "../../support/OwnedTestDirectory.h"
#include "../runtime/terrain/FoliageAuthoringTestSupport.h"
#include "editor/screens/workspace/terrain/assets/TerrainAssetCreationModal.h"
#include "editor/screens/workspace/terrain/foliage/FoliagePaletteModel.h"
#include "editor/screens/workspace/terrain/foliage/FoliagePaletteView.h"

#include <algorithm>
#include <catch2/catch_test_macros.hpp>
#include <catch2/generators/catch_generators.hpp>
#include <filesystem>
#include <imgui_internal.h>
#include <string_view>

namespace Horo::Editor {
    namespace {
        /** @brief Activates one of the packaged editor catalogs. */
        void LoadLocale(Tests::EditorGuiContextFixture &gui, const char *locale) {
            for (const auto *catalog : {"en-US", "tr-TR"})
                REQUIRE(
                    gui.localization.LoadCatalogFile(std::filesystem::path{HORO_TEST_LOCALIZATION_DIR} / (std::string{catalog} + ".json")));
            REQUIRE(gui.localization.Prepare(LocaleTag{locale}));
            REQUIRE(gui.localization.ActivatePrepared());
        }

        /** @brief Locates the actual ImGui child so tests can activate its production controls. */
        ImGuiWindow &Child(std::string_view marker) {
            const auto found = std::ranges::find_if(GImGui->Windows, [marker](const ImGuiWindow *window) {
                return window->ParentWindow && std::string_view{window->Name}.find(marker) != std::string_view::npos;
            });
            REQUIRE(found != GImGui->Windows.end());
            return **found;
        }
    }  // namespace

    TEST_CASE("Foliage palette emits only the admitted action for the captured type", "[editor][terrain][foliage][render]") {
        using namespace Terrain::FoliageAuthoringTest;
        Tests::EditorGuiContextFixture gui{{360.0F, 640.0F}};
        LoadLocale(gui, GENERATE("en-US", "tr-TR"));
        const auto source = Type();
        auto definition = Terrain::FoliageTypeDefinition::Create(source.definition, Configuration(), Capabilities());
        REQUIRE(definition.HasValue());
        const Terrain::FoliageAuthoringDefinitionReference reference{source.asset, source.definition.type, source.definition.revision, {}};
        FoliagePaletteModel palette;
        REQUIRE(palette.Replace({{reference, std::move(definition).Value(), "Long captured foliage asset name"}}).HasValue());
        FoliagePaletteFrame frame{.palette = &palette, .canEdit = true, .canCreate = true};
        const auto draw = [&] {
            gui.imgui.BeginFrame();
            ImGui::SetNextWindowPos({0, 0});
            ImGui::SetNextWindowSize({360, 640});
            ImGui::Begin("##TerrainPaletteTest");
            const auto intent = DrawFoliagePalette(ImGui::GetCursorScreenPos(), ImGui::GetContentRegionAvail(), frame, gui.context);
            ImGui::End();
            gui.imgui.EndFrame();
            return intent;
        };
        CHECK(draw().action == FoliagePaletteAction::None);
        CHECK(draw().action == FoliagePaletteAction::None);
        auto &child = Child("##foliage_palette");
        const auto select = kFoliagePaletteText.Text(gui.localization, "foliage.select_type");
        const auto selectId = ImHashStr(select.c_str(), select.size(), child.GetID(0));
        ImGui::ActivateItemByID(selectId);
        const auto chosen = draw();
        CHECK(chosen.action == FoliagePaletteAction::ChooseType);
        REQUIRE(chosen.type);
        CHECK(chosen.type->source == reference);
        CHECK_FALSE(palette.Active());
        const auto refreshId = child.GetID(kFoliagePaletteText.Text(gui.localization, "foliage.refresh").c_str());
        ImGui::ActivateItemByID(refreshId);
        CHECK(draw().action == FoliagePaletteAction::Refresh);
        const auto createLayersId = child.GetID(kFoliagePaletteText.Text(gui.localization, "foliage.create_layers").c_str());
        ImGui::ActivateItemByID(createLayersId);
        CHECK(draw().action == FoliagePaletteAction::CreateLayers);
        frame.canEdit = false;
        frame.canCreate = false;
        ImGui::ActivateItemByID(selectId);
        CHECK(draw().action == FoliagePaletteAction::None);
        ImGui::ActivateItemByID(createLayersId);
        CHECK(draw().action == FoliagePaletteAction::None);
        frame.palette = nullptr;
        ImGui::ActivateItemByID(refreshId);
        CHECK(draw().action == FoliagePaletteAction::None);
        REQUIRE(ImGui::GetDrawData());
        CHECK(ImGui::GetDrawData()->TotalVtxCount > 0);
    }

    TEST_CASE("Terrain creation submits exact asset drafts and blocks retry after retained publication",
              "[editor][terrain][asset-creation][render]") {
        const auto mode = GENERATE(TerrainAssetCreationMode::LayerSet, TerrainAssetCreationMode::FoliageType);
        const auto locale = GENERATE("en-US", "tr-TR");
        const bool retainedFailure = GENERATE(false, true);
        ::Horo::Tests::OwnedTestDirectory project{"terrain-presentation"};
        REQUIRE(std::filesystem::create_directory(project.Path() / "assets"));
        Tests::EditorGuiContextFixture gui{{360.0F, 660.0F}};
        LoadLocale(gui, locale);
        const auto material = Terrain::FoliageAuthoringTest::Asset(3);
        const auto mesh = Terrain::FoliageAuthoringTest::Asset(4);
        std::vector<TerrainCreationAssetChoice> choices{{material, TerrainCreationChoiceKind::Material, "Forest material"},
                                                        {mesh, TerrainCreationChoiceKind::Mesh, "Tree mesh"}};
        std::vector<TerrainAssetCreationDraft> submitted;
        EditorModalHost host{gui.editorEvents, gui.input};
        REQUIRE(host.OpenRoot(std::make_unique<TerrainAssetCreationModal>(gui.context, mode, project.Path(), std::move(choices),
                                                                          [&](TerrainAssetCreationDraft draft) {
            submitted.push_back(std::move(draft));
            using Return = Result<TerrainAssetCreationResult>;
            if (submitted.size() == 1)
                return Return::Failure(MakeError(Terrain::TerrainErrors::FoliageDefinitionInvalid));
            TerrainAssetCreationResult result{.publicationObserved = true};
            if (retainedFailure)
                result.failure = MakeError(Terrain::TerrainErrors::IdentityInvalid);
            return Return::Success(std::move(result));
        })).HasValue());
        const auto draw = [&] {
            host.OnUpdate(0.0F);
            gui.imgui.BeginFrame();
            host.Draw();
            gui.imgui.EndFrame();
        };
        const auto press = [&](std::string_view window, const char *key) {
            const auto label = TerrainAssetCreationModal::kTextScope.Text(gui.localization, key);
            CHECK_FALSE(label.starts_with("[missing:"));
            ImGui::ActivateItemByID(Child(window).GetID(label.c_str()));
            draw();
        };
        draw();
        draw();
        CHECK(submitted.empty());
        if (mode == TerrainAssetCreationMode::LayerSet) {
            press("##ModalFooter", "create");
            CHECK(submitted.empty());
            press("##terrain_asset_body", "add_layer");
        }
        press("##ModalFooter", "create");
        REQUIRE(submitted.size() == 1);
        CHECK(host.HasOpenModal());
        press("##ModalFooter", "create");
        REQUIRE(submitted.size() == 2);
        CHECK(host.HasOpenModal() == retainedFailure);
        if (retainedFailure) {
            press("##ModalFooter", "create");
            CHECK(submitted.size() == 2);
            REQUIRE(host.RequestCloseAllForShutdown().HasValue());
        }
        for (const auto &draft : submitted) {
            if (mode == TerrainAssetCreationMode::LayerSet) {
                CHECK(draft.destination.String() == "assets/Terrain.terrainlayers");
                CHECK(draft.materials == std::vector{material});
            } else {
                CHECK(draft.destination.String() == "assets/Foliage.foliagetype");
                CHECK(draft.materials.empty());
                CHECK(draft.foliage.assets.meshLods[0].Bytes() == mesh.Bytes());
                CHECK(draft.foliage.assets.material.Bytes() == material.Bytes());
            }
        }
    }
}  // namespace Horo::Editor
