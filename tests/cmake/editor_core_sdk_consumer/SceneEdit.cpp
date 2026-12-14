#include <Horo/Editor/SceneDocumentTransaction.h>
#include <Horo/Prefab/PrefabHardLimits.h>
#include <Horo/Prefab/PrefabObjectIdentity.h>
#include <Horo/Runtime/Scene/PrimitiveMeshDescriptor.h>
#include <Horo/Scene/ScenePrefabProjection.h>
#include <utility>

#if __has_include(<editor/core/document/SceneDocument.h>) || __has_include(<Horo/Runtime/Scene/PrimitiveMesh.h>) || \
    __has_include(<Horo/Scene/SceneRuntimeConversion.h>)
#error Editor Core SDK leaked private editor, procedural geometry, or runtime conversion headers.
#endif

static_assert(Horo::Prefab::MaximumPrefabObjectScopeDepth == Horo::Prefab::PrefabHardLimits::NestedPrefabDepth);

int main() {
    using namespace Horo;
    using namespace Horo::Editor;

    if (SceneSource::ScenePrefabProjection{}.HasBrokenInstances())
        return 9;

    const auto recipe = Runtime::PrimitiveMeshDescriptor::Defaults(Runtime::PrimitiveMeshType::Capsule);
    if (Runtime::ValidatePrimitiveMeshDescriptor(recipe).HasError())
        return 10;

    const SceneTransactionSession session{Assets::AssetId::FromBytes({1}), 1};
    const SceneSource::SceneObjectSnapshot original{.id = {1}, .name = "Before"};
    auto created = SceneDocumentTransactions::Create(session, {original});
    if (created.HasError())
        return 1;
    auto document = std::move(created).Value();

    auto before = document.Snapshot();
    if (before.HasError())
        return 2;
    const SceneTransactionContext context{session, before.Value().revision, before.Value().state, true, {}};
    const auto fingerprint = FingerprintSceneObjectContent(original, MaximumSceneObjectFingerprintBytes);
    if (fingerprint.HasError())
        return 3;

    auto replacement = original;
    replacement.name = "After";
    auto review =
        document.PreviewReplacements(context, {
                                                  {.object = original.id, .priorContent = fingerprint.Value(), .desired = replacement},
                                              });
    if (review.HasError())
        return 4;
    const auto applied = document.ApplyReviewedReplacements(context, std::move(review).Value());
    if (applied.HasError() || !applied.Value().committed)
        return 5;

    auto after = document.Snapshot();
    if (after.HasError() || after.Value().objects.size() != 1 || after.Value().objects.front().name != "After")
        return 6;
    const SceneTransactionContext undo{session, after.Value().revision, after.Value().state, true, {}};
    if (document.Replay(undo, false).HasError())
        return 7;
    auto restored = document.Snapshot();
    return restored.HasValue() && restored.Value().objects.size() == 1 && restored.Value().objects.front().name == "Before" &&
                   !restored.Value().dirty
               ? 0
               : 8;
}
