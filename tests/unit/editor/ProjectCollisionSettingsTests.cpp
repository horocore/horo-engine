#include "CollisionSettingsTestSupport.h"
#include "Horo/Assets/AssetSourcePublication.h"

#include <catch2/catch_test_macros.hpp>

namespace Horo::Tests::CollisionSettings {
    TEST_CASE("Collision store checks revision source CAS and reviewed source fences before publication", "[collision][project][store]") {
        Project project;
        const auto accepted = project.store.Load().Value();
        auto input = Input();
        input.revision = 2;
        input.layers.front().name = "Rename";
        auto next = Application::ProjectCollisionSettings::Create(input);
        REQUIRE(next.HasValue());
        const auto ownerPath = project.root / "Assets/reference.txt";
        Write(ownerPath, "before");
        const Editor::CollisionSourceFence fence{ownerPath, Assets::CaptureAssetSource(project.root, ownerPath, 1024).Value().identity};
        Write(ownerPath, "after");
        CHECK(project.store
                  .Save(accepted, next.Value(), Editor::CollisionPublicationSourceFence{project.registry.Snapshot(), std::span{&fence, 1}})
                  .HasError());
        CHECK(project.store.Load().Value().identity == accepted.identity);
        REQUIRE(project.store.Save(accepted, next.Value()).HasValue());
        CHECK(project.store.Save(accepted, next.Value()).HasError());
        CHECK(project.store.Load().Value().settings->Input().revision == 2);
        CHECK(accepted.settings->Schema()->SemanticFingerprint() == next.Value().Schema()->SemanticFingerprint());
    }
}  // namespace Horo::Tests::CollisionSettings
