#include "editor/core/document/SceneDocumentPersistenceInternal.h"
#include "editor/core/document/SceneFileInspection.h"

namespace Horo::Editor::ScenePersistenceDetail {
    Json SceneJson(const SceneDocumentSnapshot &snapshot) {
        return SceneSource::Detail::SceneJson({snapshot.objects, snapshot.prefabInstances, snapshot.childScenes}).ToJson();
    }

    [[nodiscard]] std::vector<std::byte> Bytes(const std::string_view value) {
        const auto *begin = reinterpret_cast<const std::byte *>(value.data());
        return {begin, begin + value.size()};
    }

    [[nodiscard]] std::filesystem::path RecoveryPath(const std::filesystem::path &absoluteProjectRoot) {
        return absoluteProjectRoot / ".horo/local/recovery/default-scene.hororecovery";
    }

    [[nodiscard]] std::string SceneChecksum(const Json &scene) {
        return FingerprintSceneBytes(scene.dump()).checksum;
    }
}  // namespace Horo::Editor::ScenePersistenceDetail
