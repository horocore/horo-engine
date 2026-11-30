#pragma once
#include "Horo/Editor/NavigationSettingsWorkflow.h"
#include "Horo/Scene/SceneSource.h"
#include "NavigationAuthoredSceneTestSupport.h"

#include <array>
#include <catch2/catch_test_macros.hpp>

namespace Horo::Tests::NavigationSettingsSupport {
    namespace E = Editor;

    inline Assets::AssetRecord Record(std::uint8_t asset, std::string_view type, std::string_view path) {
        return {Asset(asset), Assets::AssetTypeId::Parse(type).Value(), ProjectPath::Parse(path).Value(),
                ProjectPath::Parse(std::string(path) + ".horo").Value()};
    }

    struct Fixture final {
        Assets::AssetRegistry registry;
        E::NavigationDefinitionDocument definition =
            E::NavigationDefinitionDocument::Open(Asset(1), 1, 1, N::NavigationDefinition::Create(Definition()).Value()).Value();
        E::SceneDocumentTransactions first = E::SceneDocumentTransactions::Create({Asset(2), 1}, Objects()).Value();
        E::SceneDocumentTransactions second = E::SceneDocumentTransactions::Create({Asset(3), 1}, Objects()).Value();
        std::array<E::NavigationDefinitionDocument *, 1> definitions{&definition};
        std::array<E::SceneDocumentTransactions *, 2> scenes{&first, &second};
        E::NavigationSettingsWorkflow workflow{registry, definitions, scenes};

        Fixture() {
            REQUIRE(registry
                        .Publish({Record(1, "core.navmesh", "assets/nav.horoasset"), Record(2, "core.scene", "assets/a.horo"),
                                  Record(3, "core.scene", "assets/b.horo")})
                        .status == Assets::AssetRegistryBuildStatus::Complete);
        }

        E::NavigationSettingsReview Removal() {
            const std::array<E::NavigationDefinitionEdit, 1> edits{
                E::RemoveNavigationProfile{Id<N::NavigationAgentProfileId>(1), Id<N::NavigationAgentProfileId>(2)}};
            auto review = workflow.Preview(Asset(1), edits);
            REQUIRE(review.HasValue());
            return std::move(review).Value();
        }
    };
}  // namespace Horo::Tests::NavigationSettingsSupport
