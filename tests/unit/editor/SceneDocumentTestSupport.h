#pragma once

#include "Horo/Runtime/Scene/RuntimeScene.h"
#include "SceneDocumentCoreTestSupport.h"
#include "editor/document/EditorViewportSceneExtractor.h"
#include "editor/document/RuntimeSceneConversion.h"

namespace Horo::Editor::SceneDocumentTestSupport {

    [[nodiscard]] inline std::unique_ptr<Horo::Runtime::RuntimeScene> MakeRuntimeScene(const Horo::Editor::SceneDocument &document) {
        auto definition = Horo::Editor::ConvertSceneDocumentToRuntime(document.Snapshot(), Horo::Runtime::SceneDefinitionId{1});
        REQUIRE((definition.HasValue()));
        auto scene = Horo::Runtime::RuntimeScene::Create(definition.Value(), Horo::Runtime::SceneRuntimeId{1});
        REQUIRE((scene.HasValue()));
        return std::move(scene).Value();
    }
}  // namespace Horo::Editor::SceneDocumentTestSupport
