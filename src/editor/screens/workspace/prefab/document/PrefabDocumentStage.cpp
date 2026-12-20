#include "Horo/Prefab/PrefabErrors.h"
#include "Horo/Prefab/PrefabSceneExpansion.h"
#include "Horo/Prefab/PrefabValueOverrides.h"
#include "Horo/Runtime/Scene/RuntimeScene.h"
#include "Horo/Scene/PrefabComponentProjection.h"
#include "editor/screens/workspace/prefab/document/PrefabDocumentSession.h"

#include <limits>

namespace Horo::Editor {
    namespace {
        /** @brief Synchronous assetless stage for headless document compositions. */
        class AssetlessStage final : public EditorPrefabStage {
        public:
            explicit AssetlessStage(std::unique_ptr<Runtime::RuntimeScene> scene) : scene_(std::move(scene)) {}

            Result<void> Advance() override {
                return Result<void>::Success();
            }

            std::optional<Runtime::RuntimeSceneView> View() const noexcept override {
                return scene_->View();
            }

        private:
            std::unique_ptr<Runtime::RuntimeScene> scene_;
        };

        /** @brief Admits an isolated definition without supplying any native or asset authority. */
        Result<std::unique_ptr<EditorPrefabStage>> PrepareAssetlessStage(Runtime::SceneRuntimeId id,
                                                                         const Runtime::RuntimeSceneDefinition &definition) {
            auto scene = Runtime::RuntimeScene::Create(definition, id);
            if (scene.HasError())
                return Result<std::unique_ptr<EditorPrefabStage>>::Failure(scene.ErrorValue());
            return Result<std::unique_ptr<EditorPrefabStage>>::Success(std::make_unique<AssetlessStage>(std::move(scene).Value()));
        }

        /** @brief Projects complete source payloads without instantiating gameplay providers or executing callbacks. */
        Result<std::vector<Prefab::PrefabRuntimeComponentProjection>> Components(const Prefab::EffectivePrefabCandidate &candidate) {
            std::vector<Prefab::PrefabRuntimeComponentProjection> result;
            for (const auto &object : candidate.Objects()) {
                Prefab::PrefabRuntimeComponentProjection projection{.object = object.key};
                for (const auto &component : object.object.components) {
                    auto projected = SceneSource::ProjectPrefabBuiltinComponent(component, projection.components, projection.primitiveMesh);
                    if (projected.HasError())
                        return Result<std::vector<Prefab::PrefabRuntimeComponentProjection>>::Failure(projected.ErrorValue());
                    if (!projected.Value())
                        projection.components.gameplayComponents.push_back(component.component);
                }
                projection.components.behaviors = object.object.behaviors;
                result.push_back(std::move(projection));
            }
            return Result<std::vector<Prefab::PrefabRuntimeComponentProjection>>::Success(std::move(result));
        }

        /** @brief Builds the entire runtime definition and actual registered asset requirements before any host activation. */
        Result<Runtime::RuntimeSceneDefinition> Definition(const Prefab::EffectivePrefabCandidate &candidate,
                                                           const Prefab::PrefabLimitProfile &limits, Runtime::SceneDefinitionId id,
                                                           Runtime::SceneDefinitionRevision revision) {
            auto identities = Prefab::RemapPrefabCandidateToScene(candidate, {}, {}, limits);
            if (identities.HasError())
                return Result<Runtime::RuntimeSceneDefinition>::Failure(identities.ErrorValue());
            auto components = Components(candidate);
            if (components.HasError())
                return Result<Runtime::RuntimeSceneDefinition>::Failure(components.ErrorValue());
            auto subtree = Prefab::ExpandPrefabSceneSubtree(candidate, identities.Value(), components.Value(), {}, limits);
            if (subtree.HasError())
                return Result<Runtime::RuntimeSceneDefinition>::Failure(subtree.ErrorValue());
            Runtime::SceneDefinitionBuilder builder(id, revision);
            for (const auto &entity : subtree.Value().Entities())
                builder.Add(entity);
            for (const auto &dependency : candidate.Revision().dependencies) {
                if (dependency.assetType.Value() == "core.prefab")
                    continue;
                if (auto required = builder.RequireAsset({dependency.assetId, dependency.assetType}); required.HasError())
                    return Result<Runtime::RuntimeSceneDefinition>::Failure(required.ErrorValue());
            }
            return std::move(builder).Build();
        }
    }  // namespace

    /** @copydoc PrefabDocumentSession::ResolveDraft */
    Result<Prefab::EffectivePrefabCandidate> PrefabDocumentSession::ResolveDraft(const Prefab::PrefabDocument &draft,
                                                                                 const Sha256Digest &digest,
                                                                                 const Assets::AssetRegistrySnapshot &registry,
                                                                                 const Prefab::PrefabSourceResolverSnapshot &dependencies,
                                                                                 const CancellationToken &cancellation) const {
        if (!dependencies.DependencyGraph().SharesPublication(registry))
            return Result<Prefab::EffectivePrefabCandidate>::Failure(MakeError(Prefab::PrefabErrors::ResolutionStale));
        std::vector<Prefab::PrefabDependencySource> sources;
        for (const auto &dependency : dependencies.Sources())
            if (dependency.document.Data().assetId != draft.Data().assetId)
                sources.push_back(dependency);
        sources.push_back({draft, {draft.Data().projectVersion, digest}});
        auto resolver = Prefab::BuildPrefabSourceResolverSnapshot(registry, std::move(sources), limits_, {},
                                                                  dependencies.ValueSchemas()
                                                                      ? std::make_shared<const Prefab::PrefabValueSchemaSnapshot>(
                                                                            *dependencies.ValueSchemas())
                                                                      : nullptr);
        if (resolver.HasError())
            return Result<Prefab::EffectivePrefabCandidate>::Failure(resolver.ErrorValue());
        return resolver.Value().Resolve(draft.Data().assetId, Prefab::PrefabInstanceId::Create(identity_.instance.Value()).Value(), limits_,
                                        cancellation);
    }

    /** @copydoc PrefabDocumentSession::ActivateStage */
    Result<void> PrefabDocumentSession::ActivateStage(const Assets::AssetRegistrySnapshot &registry,
                                                      const Prefab::PrefabSourceResolverSnapshot &dependencies,
                                                      const Runtime::SceneRuntimeId runtimeId, const EditorPrefabStageFactory &factory) {
        if (auto admitted = Admit({owner_, identity_.instance, revision_}); admitted.HasError())
            return admitted;
        if (preview_.revision == std::numeric_limits<std::uint64_t>::max())
            return Result<void>::Failure(MakeError(Prefab::PrefabErrors::WorkBudgetExceeded));
        auto candidate = ResolveDraft(*source_, state_, registry, dependencies, {});
        if (candidate.HasError())
            return Result<void>::Failure(candidate.ErrorValue());
        auto definition = Definition(candidate.Value(), limits_, {identity_.instance.Value()}, {preview_.revision + 1});
        if (definition.HasError())
            return Result<void>::Failure(definition.ErrorValue());
        auto prepared = factory ? factory(runtimeId, definition.Value()) : PrepareAssetlessStage(runtimeId, definition.Value());
        if (prepared.HasError())
            return Result<void>::Failure(prepared.ErrorValue());
        if (!prepared.Value())
            return Result<void>::Failure(MakeError(Prefab::PrefabErrors::DependencyUnavailable));

        ReleaseStage();
        preview_.stage = std::move(prepared).Value();
        preview_.published = preview_.stage->View().has_value();
        if (preview_.published)
            ++preview_.revision;
        return Result<void>::Success();
    }

    /** @copydoc PrefabDocumentSession::AdvanceStage */
    Result<bool> PrefabDocumentSession::AdvanceStage() {
        if (auto admitted = Admit({owner_, identity_.instance, revision_}); admitted.HasError())
            return Result<bool>::Failure(admitted.ErrorValue());
        if (!preview_.stage)
            return Result<bool>::Success(false);
        if (preview_.published)
            return Result<bool>::Success(true);
        if (auto advanced = preview_.stage->Advance(); advanced.HasError()) {
            ReleaseStage();
            return Result<bool>::Failure(advanced.ErrorValue());
        }
        if (!preview_.stage->View())
            return Result<bool>::Success(false);
        preview_.published = true;
        ++preview_.revision;
        return Result<bool>::Success(true);
    }

    /** @copydoc PrefabDocumentSession::StageView */
    std::optional<Runtime::RuntimeSceneView> PrefabDocumentSession::StageView() const noexcept {
        return preview_.published ? preview_.stage->View() : std::nullopt;
    }

    /** @copydoc PrefabDocumentSession::ReleaseStage */
    void PrefabDocumentSession::ReleaseStage() noexcept {
        preview_.published = false;
        preview_.stage.reset();
    }
}  // namespace Horo::Editor
