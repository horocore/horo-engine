#include "EnvironmentQueryWorkspaceSource.h"

#include "EnvironmentQueryWorkspaceDocument.h"
#include "Horo/AI/EnvironmentQuerySourceCodec.h"
#include "Horo/Assets/AssetCookInputSnapshot.h"
#include "Horo/Assets/AssetSourcePublication.h"
#include "Horo/Foundation/PathUtils.h"

#include <cstddef>
#include <span>
#include <utility>

namespace Horo::Editor::EnvironmentQueryWorkspaceSource {
    using AI::EnvironmentQuerySourceCodec;

    /** @copydoc ReadEditableSettings */
    Result<EditableEnvironmentQuerySettings> ReadEditableSettings(const AI::EnvironmentQueryAsset &query,
                                                                  const AI::QuerySchemaRegistry &registry) {
        using Settings = Result<EditableEnvironmentQuerySettings>;
        const auto *item = registry.Find(query.ResultSchema().itemType);
        if (item && item->kind == AI::QueryItemKind::Actor) {
            auto perception = AI::ReadBuiltinPerceptionQuerySettings(query, registry);
            return perception.HasValue() ? Settings::Success(std::move(perception).Value())
                                         : Settings::Failure(std::move(perception).ErrorValue());
        }
        auto point = AI::ReadBuiltinPointQuerySettings(query, registry);
        return point.HasValue() ? Settings::Success(std::move(point).Value()) : Settings::Failure(std::move(point).ErrorValue());
    }

    /** @copydoc SetEditableSettings */
    void SetEditableSettings(EnvironmentQueryWorkspaceDocument &document, const EditableEnvironmentQuerySettings &settings) {
        document.settings.reset();
        document.perception.reset();
        if (const auto *point = std::get_if<AI::BuiltinPointQuerySettings>(&settings))
            document.settings = *point;
        else
            document.perception = std::get<AI::BuiltinPerceptionQuerySettings>(settings);
    }

    /** @copydoc CaptureQuerySource */
    Result<Assets::AssetCookInputSnapshot> CaptureQuerySource(const std::filesystem::path &root,
                                                              const Assets::AssetRegistrySnapshot &registry, Assets::AssetId source) {
        const Assets::AssetCookLimits limits{.maximumSourceBytes = EnvironmentQuerySourceCodec::MaximumBytes, .maximumAssets = 1};
        return Assets::AssetCookInputSnapshot::CaptureSelected(root, registry, std::span{&source, 1}, limits,
                                                               EnvironmentQuerySourceCodec::MaximumBytes);
    }

    /** @copydoc CaptureQuerySidecar */
    Result<Assets::AssetSourceIdentity> CaptureQuerySidecar(const std::filesystem::path &root, const Assets::AssetRecord &record) {
        constexpr std::size_t MaximumIdentitySidecarBytes = 1U << 20U;
        const auto captured =
            Assets::CaptureAssetSource(root, Foundation::Paths::Resolve(root, record.metadataPath), MaximumIdentitySidecarBytes);
        if (captured.HasError())
            return Result<Assets::AssetSourceIdentity>::Failure(captured.ErrorValue());
        return Result<Assets::AssetSourceIdentity>::Success(captured.Value().identity);
    }

    /** @copydoc RegisteredQueryDocument */
    bool RegisteredQueryDocument(const EnvironmentQueryWorkspaceDocument &document, const Assets::AssetRegistrySnapshot &registry) {
        const auto *record = registry.Find(document.asset);
        return record && record->type.Value() == AI::EnvironmentQuerySourceAssetType &&
               record->sourcePath.String() == document.identity.key.source.Value();
    }

    /** @copydoc DescriptorAvailability */
    QueryDescriptorAvailability DescriptorAvailability(const AI::EnvironmentQueryAsset &query,
                                                       const AI::QuerySchemaRegistry *registry) {
        if (!registry)
            return QueryDescriptorAvailability::RegistryUnavailable;
        return AI::EnvironmentQueryPlan::Compile(query, *registry).HasValue() ? QueryDescriptorAvailability::Validated
                                                                              : QueryDescriptorAvailability::Incompatible;
    }
}  // namespace Horo::Editor::EnvironmentQueryWorkspaceSource
