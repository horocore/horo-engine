#pragma once
#include "CollisionPolicyTestSupport.h"
#include "Horo/Editor/ProjectMutation.h"
#include "Horo/Editor/CollisionProjectSettingsSession.h"
#include "Horo/Editor/NativeAssetRegistrySource.h"
#include "Horo/Foundation/Platform.h"
#include "Horo/Scene/SceneSource.h"
#include "OwnedTestDirectory.h"

#include <algorithm>
#include <array>
#include <fstream>

namespace Horo::Tests::CollisionSettings {
    inline void Write(const std::filesystem::path &path, const std::string_view source) {
        std::filesystem::create_directories(path.parent_path());
        std::ofstream output(path, std::ios::binary | std::ios::trunc);
        output.write(source.data(), static_cast<std::streamsize>(source.size()));
        output.close();
        REQUIRE(output.good());
    }

    inline Application::ProjectCollisionSettingsInput RemoveSpare(Application::ProjectCollisionSettingsInput input) {
        const auto id = IdOf<Physics::CollisionProfileId>(3);
        std::erase_if(input.schema.profiles, [id](const auto &v) {
            return v.id == id;
        });
        std::erase_if(input.profiles, [id](const auto &v) {
            return v.id == id;
        });
        return input;
    }

    class Project final {
    public:
        OwnedTestDirectory directory{"collision settings UTF8-图"};
        std::filesystem::path root{std::filesystem::canonical(directory.Path())};
        NativeDurableFileSystem files;
        Editor::ProjectMutationCoordinator mutations{files};
        Assets::AssetRegistry registry;
        Editor::CollisionInventoryEvidence inventory;
        Editor::CollisionActivationEvidence activation{.revision = 1, .state = Editor::CollisionActivationState::NoPhysics};
        std::shared_ptr<const Assets::IAssetRegistrySource> source{CreateSource()};
        Editor::ProjectCollisionSettingsStore store{files, mutations, root, "collision-project", *source};

        /** @brief Retains the real native inventory owner before entering any allocation-fault scope. */
        std::shared_ptr<const Assets::IAssetRegistrySource> CreateSource() {
            auto created = Editor::CreateNativeAssetRegistrySource(root, "collision-project", 1);
            REQUIRE(created.HasValue());
            return std::move(created).Value();
        }

        explicit Project(Application::ProjectCollisionSettingsInput input = Input()) {
            std::filesystem::create_directories(root / ".horo");
            std::filesystem::create_directories(root / "Assets");
            auto document = Application::ProjectCollisionSettings::Create(std::move(input));
            REQUIRE(document.HasValue());
            REQUIRE(store.Save(std::nullopt, document.Value()).HasValue());
            Rebuild();
        }

        void Rebuild() {
            auto report = Assets::RebuildAssetRegistry(registry, root, Assets::AssetRegistryOpenMode::Edit);
            REQUIRE(report.HasValue());
            REQUIRE(report.Value().status == Assets::AssetRegistryBuildStatus::Complete);
            inventory = {report.Value().publishedRevision, report.Value().status};
        }

        std::shared_ptr<Editor::CollisionProjectSettingsSession> Open(Editor::SceneDocumentTransactions *scene = nullptr) {
            const Editor::CollisionProjectSettingsOwners owners{registry,
                                                                files,
                                                                mutations,
                                                                inventory,
                                                                *source,
                                                                scene,
                                                                scene ? root / "Assets/Scene.horoasset" : std::filesystem::path{},
                                                                {}};
            auto result = Editor::CollisionProjectSettingsSession::Open(root, "collision-project", owners, activation);
            REQUIRE(result.HasValue());
            return result.Value();
        }

        void Scene(const std::string_view bytes) {
            Write(root / "Assets/Scene.horoasset", bytes);
            Write(root / "Assets/Scene.horoasset.horo",
                  R"({"schemaVersion":1,"assetId":"10213243-5465-7687-98a9-bacbdcedfe0f","assetType":"core.scene"})");
            Rebuild();
        }
    };

    inline void Commit(Editor::CollisionProjectSettingsSession &session, Application::ProjectCollisionSettingsInput input) {
        auto preview = session.Preview(std::move(input));
        REQUIRE(preview.HasValue());
        REQUIRE(preview.Value().CanCommit());
        REQUIRE(session.Commit(preview.Value()).HasValue());
    }
}  // namespace Horo::Tests::CollisionSettings
